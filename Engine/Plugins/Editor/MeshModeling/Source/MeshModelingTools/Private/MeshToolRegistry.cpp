#include "MeshModelingToolsLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <MeshModelingTools/MeshToolRegistry.h>
#include <MeshModelingTools/MeshToolSession.h>

// 메시 도구의 목록과 지난번 설정이다(Docs/Design/MeshModeling 2.2절, 2.5절).
namespace rocks::editor {

MeshToolRegistry::MeshToolRegistry(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator), sessions_(allocator), kept_(allocator) {
}

MeshToolRegistry::~MeshToolRegistry() noexcept {
    // 남은 토큰이나 세션이 나중에 놓이면 부서진 등록부에 닿는다.
    if (!entries_.IsEmpty() || !sessions_.IsEmpty()) {
        Log::Fatal(
            LogMeshModeling,
            "{Tools} mesh tools and {Sessions} tool sessions were still registered when their "
            "registry ended",
            entries_.Size(), sessions_.Size());
    }
}

Result<MeshToolToken> MeshToolRegistry::Register(MeshToolDesc&& desc) noexcept {
    if (desc.id.IsEmpty() || desc.displayName.IsEmpty() || !desc.make.IsBound()) {
        return Result<MeshToolToken>::Failure(ErrorCode::InvalidArgument);
    }

    if (Find(desc.id) != nullptr) {
        return Result<MeshToolToken>::Failure(ErrorCode::AlreadyExists);
    }

    // 같은 묶음끼리 모으고 그 안에서 order로 늘어놓는다.
    usize at = entries_.Size();
    for (usize index = 0; index < entries_.Size(); ++index) {
        const Entry& other = *entries_[index];
        if (other.group.View() != desc.group) {
            continue;
        }

        if (desc.order < other.order) {
            at = index;
            break;
        }

        at = index + 1;
    }

    auto made = UniquePtr<Entry>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<MeshToolToken>::Failure(made.Error());
    }

    Entry& entry = *made.Value();
    auto named = entry.id.TryAssign(desc.id);
    if (named) {
        named = entry.group.TryAssign(desc.group);
    }

    if (!named) {
        return Result<MeshToolToken>::Failure(named.Error());
    }

    entry.lease = Move(desc.lease);
    entry.handle = nextHandle_;
    entry.displayName = Move(desc.displayName);
    entry.toolTip = Move(desc.toolTip);
    entry.icon = desc.icon;
    entry.order = desc.order;
    entry.settings = desc.settings;
    entry.canStart = Move(desc.canStart);
    entry.make = Move(desc.make);
    if (auto inserted = entries_.TryInsert(Move(made.Value()), at); !inserted) {
        return Result<MeshToolToken>::Failure(inserted.Error());
    }

    const uint64 handle = nextHandle_++;
    for (MeshToolSession* session : sessions_) {
        session->OnToolListChanged();
    }

    return Result<MeshToolToken>::Success(MeshToolToken(*this, handle));
}

MeshToolItem MeshToolRegistry::At(usize index) const noexcept {
    const Entry& entry = *entries_[index];
    return {.id = entry.id.View(),
            .displayName = &entry.displayName,
            .toolTip = &entry.toolTip,
            .icon = entry.icon,
            .group = entry.group.View()};
}

const MeshToolRegistry::Entry* MeshToolRegistry::Find(StringView id) const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->id.View() == id) {
            return entry.Get();
        }
    }

    return nullptr;
}

void MeshToolRegistry::Release(uint64 handle) noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index]->handle != handle) {
            continue;
        }

        // 목록에서 먼저 빼 세션이 다시 켜지 못하게 한다. 항목은 알림이 끝날 때까지 산다.
        UniquePtr<Entry> removed = Move(entries_[index]);
        (void)entries_.TryRemoveAt(index, 1);
        for (MeshToolSession* session : sessions_) {
            session->OnToolUnregistered(handle);
            session->OnToolListChanged();
        }

        return;
    }
}

Result<void> MeshToolRegistry::AddSession(MeshToolSession& session) noexcept {
    return sessions_.TryPushBack(&session);
}

void MeshToolRegistry::RemoveSession(MeshToolSession& session) noexcept {
    for (usize index = 0; index < sessions_.Size(); ++index) {
        if (sessions_[index] == &session) {
            (void)sessions_.TryRemoveAt(index, 1);
            return;
        }
    }
}

Span<const uint8> MeshToolRegistry::SettingsOf(StringView id) const noexcept {
    for (const KeptSettings& kept : kept_) {
        if (kept.id.View() == id) {
            return kept.bytes.View();
        }
    }

    return {};
}

Result<void> MeshToolRegistry::KeepSettings(StringView id, Array<uint8>&& bytes) noexcept {
    for (KeptSettings& kept : kept_) {
        if (kept.id.View() == id) {
            kept.bytes = Move(bytes);
            return Result<void>::Success();
        }
    }

    KeptSettings added(allocator_);
    if (auto named = added.id.TryAssign(id); !named) {
        return named;
    }

    added.bytes = Move(bytes);
    return kept_.TryPushBack(Move(added));
}

} // namespace rocks::editor
