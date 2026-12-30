#include <EditorFramework/MessageLog/MessageLogRegistry.h>

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/MessageLog/MessageLogListing.h>

#include <Core/Diagnostics/Log.h>

namespace rocks::editor {

MessageLogRegistry::MessageLogRegistry(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator) {
}

Result<void> MessageLogRegistry::Register(StringView id, Text displayName,
                                          MessageLogListing& listing) noexcept {
    if (id.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize existing = 0;
    if (Find(id, existing)) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    String copied(allocator_);
    if (auto assigned = copied.TryAssign(id); !assigned) {
        return assigned;
    }

    if (auto added = entries_.TryPushBack(Entry{.id = Move(copied),
                                                .displayName = Move(displayName),
                                                .listing = &listing,
                                                .serial = nextSerial_});
        !added) {
        return added;
    }

    ++nextSerial_;
    ++version_;
    return Result<void>::Success();
}

Result<void> MessageLogRegistry::Unregister(StringView id) noexcept {
    usize index = 0;
    if (!Find(id, index)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (entries_[index].serial == requestedSerial_) {
        requestedSerial_ = 0;
    }

    if (auto removed = entries_.TryRemoveAt(index); !removed) {
        return removed;
    }

    ++version_;
    return Result<void>::Success();
}

StringView MessageLogRegistry::IdAt(usize index) const noexcept {
    return entries_[index].id.View();
}

const Text& MessageLogRegistry::NameAt(usize index) const noexcept {
    return entries_[index].displayName;
}

MessageLogListing& MessageLogRegistry::ListingAt(usize index) const noexcept {
    return *entries_[index].listing;
}

uint32 MessageLogRegistry::SerialAt(usize index) const noexcept {
    return entries_[index].serial;
}

bool MessageLogRegistry::Find(StringView id, usize& index) const noexcept {
    for (usize at = 0; at < entries_.Size(); ++at) {
        if (entries_[at].id.View() == id) {
            index = at;
            return true;
        }
    }

    return false;
}

void MessageLogRegistry::SetShowAction(ShowAction&& action) noexcept {
    show_ = Move(action);
}

bool MessageLogRegistry::Show(StringView id) noexcept {
    usize index = 0;
    if (!Find(id, index)) {
        Log::Warning(LogEditorFramework,
                     "The message log '{Id}' was asked for but is not registered", id);
        return false;
    }

    return ShowEntry(index);
}

bool MessageLogRegistry::ShowSerial(uint32 serial) noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].serial == serial) {
            return ShowEntry(index);
        }
    }

    Log::Warning(LogEditorFramework,
                 "The message log of a notification link is no longer registered; nothing is "
                 "shown");
    return false;
}

bool MessageLogRegistry::TakeShowRequest(usize& index) noexcept {
    const uint32 serial = requestedSerial_;
    requestedSerial_ = 0;
    if (serial == 0) {
        return false;
    }

    for (usize at = 0; at < entries_.Size(); ++at) {
        if (entries_[at].serial == serial) {
            index = at;
            return true;
        }
    }

    return false;
}

bool MessageLogRegistry::ShowEntry(usize index) noexcept {
    if (!show_.IsBound()) {
        Log::Warning(LogEditorFramework,
                     "The message log '{Id}' was asked for but the shell is not running; the "
                     "Message Log is not opened",
                     entries_[index].id.View());
        return false;
    }

    requestedSerial_ = entries_[index].serial;
    ++version_;
    show_.Execute();
    return true;
}

} // namespace rocks::editor
