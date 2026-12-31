#include "MaterialNodeValidation.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <MaterialSchema/MaterialNodeLibraryListener.h>
#include <MaterialSchema/MaterialSchemaModule.h>

// 머티리얼 노드의 등록 라이브러리다(Docs/Design/Terrain 14.6.1절).
namespace rocks::material {

namespace {

// 엔진 노드 묶음의 이름과 엔진 노드 전용 종류 접두사다.
constexpr StringView BuiltinGroupName = "Material";
constexpr StringView BuiltinTypePrefix = "Material.";

bool HasBuiltinPrefix(StringView type) noexcept {
    return type.ByteCount() >= BuiltinTypePrefix.ByteCount() &&
           detail::SameNodeKey(StringView(type.Data(), BuiltinTypePrefix.ByteCount()),
                               BuiltinTypePrefix);
}

const MaterialNodeDefinition*
FindInGroup(Span<const Span<const MaterialNodeDefinition>> definitions, StringView type) noexcept {
    for (const Span<const MaterialNodeDefinition> list : definitions) {
        for (const MaterialNodeDefinition& definition : list) {
            if (detail::SameNodeKey(definition.type, type)) {
                return &definition;
            }
        }
    }

    return nullptr;
}

// 이름이나 정의 이름이 kind와 겹치는 첫 출력이다.
const MaterialCustomOutputKind* FindOutputName(Span<const MaterialCustomOutputKind> outputs,
                                               const MaterialCustomOutputKind& kind) noexcept {
    for (const MaterialCustomOutputKind& other : outputs) {
        if (detail::SameNodeKey(other.name, kind.name) ||
            detail::SameNodeKey(other.defineName, kind.defineName)) {
            return &other;
        }
    }

    return nullptr;
}

const MaterialCustomOutputKind* FindOutputType(Span<const MaterialCustomOutputKind> outputs,
                                               StringView type) noexcept {
    for (const MaterialCustomOutputKind& kind : outputs) {
        if (detail::SameNodeKey(kind.type, type)) {
            return &kind;
        }
    }

    return nullptr;
}

// 출력마다 물리 재질을 주는 첫 출력이다. 머티리얼의 목록이 하나라 이런 종류도 하나다.
const MaterialCustomOutputKind*
FindPhysicalMaterialOutput(Span<const MaterialCustomOutputKind> outputs) noexcept {
    for (const MaterialCustomOutputKind& kind : outputs) {
        if (!kind.assetField.IsEmpty()) {
            return &kind;
        }
    }

    return nullptr;
}

// 묶음 혼자서 볼 수 있는 검사다.
Result<void> ValidateGroup(const MaterialNodeGroup& group) noexcept {
    usize count = 0;
    for (const Span<const MaterialNodeDefinition> list : group.definitions) {
        for (const MaterialNodeDefinition& definition : list) {
            ++count;
            if (auto valid = detail::ValidateNodeDefinition(definition); !valid) {
                return valid;
            }

            // 앞에서 같은 이름이 먼저 찾아지면 중복이다.
            if (HasBuiltinPrefix(definition.type) ||
                FindInGroup(group.definitions, definition.type) != &definition) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    for (const MaterialCustomOutputKind& kind : group.customOutputs) {
        const MaterialNodeDefinition* definition = FindInGroup(group.definitions, kind.type);
        // 앞에서 같은 종류나 이름이 먼저 찾아지면 중복이다.
        if (definition == nullptr || !detail::IsValidCustomOutput(kind, *definition) ||
            FindOutputType(group.customOutputs, kind.type) != &kind ||
            FindOutputName(group.customOutputs, kind) != &kind ||
            (!kind.assetField.IsEmpty() &&
             FindPhysicalMaterialOutput(group.customOutputs) != &kind)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return group.name.IsEmpty() || count == 0 ? Result<void>::Failure(ErrorCode::InvalidArgument)
                                              : Result<void>::Success();
}

} // namespace

MaterialNodeSnapshot::MaterialNodeSnapshot(Allocator& allocator, uint64 revision) noexcept
    : revision_(revision), groups_(allocator) {
}

const MaterialNodeDefinition* MaterialNodeSnapshot::Find(StringView type) const noexcept {
    for (const MaterialNodeGroup& group : groups_) {
        if (const MaterialNodeDefinition* found = FindInGroup(group.definitions, type)) {
            return found;
        }
    }

    return nullptr;
}

const MaterialCustomOutputKind*
MaterialNodeSnapshot::FindRegisteredCustomOutput(StringView type) const noexcept {
    for (const MaterialNodeGroup& group : RegisteredGroups()) {
        if (const MaterialCustomOutputKind* found = FindOutputType(group.customOutputs, type)) {
            return found;
        }
    }

    return nullptr;
}

MaterialNodeRegistration::MaterialNodeRegistration(MaterialNodeRegistration&& other) noexcept
    : library_(other.library_), id_(other.id_) {
    other.library_ = nullptr;
    other.id_ = 0;
}

MaterialNodeRegistration&
MaterialNodeRegistration::operator=(MaterialNodeRegistration&& other) noexcept {
    if (this != &other) {
        Reset();
        library_ = other.library_;
        id_ = other.id_;
        other.library_ = nullptr;
        other.id_ = 0;
    }

    return *this;
}

MaterialNodeRegistration::~MaterialNodeRegistration() noexcept {
    Reset();
}

void MaterialNodeRegistration::Reset() noexcept {
    if (library_ != nullptr) {
        MaterialNodeLibrary* library = library_;
        library_ = nullptr;
        library->Unregister(id_);
        id_ = 0;
    }
}

MaterialNodeLibraryListener::MaterialNodeLibraryListener(MaterialNodeLibrary& library,
                                                         void* context, Callback callback) noexcept
    : library_(&library), context_(context), callback_(callback) {
    platform::LockGuard lock(library.listenerMutex_);
    next_ = library.listeners_;
    if (next_ != nullptr) {
        next_->previous_ = this;
    }

    library.listeners_ = this;
}

MaterialNodeLibraryListener::~MaterialNodeLibraryListener() noexcept {
    platform::LockGuard lock(library_->listenerMutex_);
    if (previous_ != nullptr) {
        previous_->next_ = next_;
    } else {
        library_->listeners_ = next_;
    }

    if (next_ != nullptr) {
        next_->previous_ = previous_;
    }
}

MaterialNodeLibrary::MaterialNodeLibrary(Allocator& allocator) noexcept
    : allocator_(&allocator), entries_(allocator) {
}

MaterialNodeLibrary::~MaterialNodeLibrary() noexcept = default;

MaterialNodeLibrary& MaterialNodeLibrary::Get() noexcept {
    // 라이브러리가 allocator보다 먼저 없어지는 순서다.
    static SystemAllocator allocator;
    static MaterialNodeLibrary library(allocator);
    return library;
}

Result<SharedPtr<const MaterialNodeSnapshot>> MaterialNodeLibrary::Current() noexcept {
    using Outcome = Result<SharedPtr<const MaterialNodeSnapshot>>;
    platform::LockGuard lock(mutex_);
    if (snapshot_) {
        return Outcome::Success(snapshot_);
    }

    auto made = SharedPtr<MaterialNodeSnapshot>::TryMake(*allocator_, *allocator_, revision_);
    if (!made) {
        return Outcome::Failure(made.Error());
    }

    Array<MaterialNodeGroup>& groups = made.Value()->groups_;
    if (auto reserved = groups.TryReserve(entries_.Size() + 1); !reserved) {
        return Outcome::Failure(reserved.Error());
    }

    // 용량을 미리 잡았으므로 아래 추가는 실패하지 않는다.
    (void)groups.TryPushBack(MaterialNodeGroup{BuiltinGroupName, BuiltinMaterialNodeGroups(),
                                               BuiltinMaterialCustomOutputs(), nullptr,
                                               ModuleLease()});
    for (const Entry& entry : entries_) {
        (void)groups.TryPushBack(entry.group);
    }

    snapshot_ = SharedPtr<const MaterialNodeSnapshot>(Move(made.Value()));
    return Outcome::Success(snapshot_);
}

uint64 MaterialNodeLibrary::Revision() const noexcept {
    platform::LockGuard lock(mutex_);
    return revision_;
}

Result<MaterialNodeRegistration> MaterialNodeLibrary::Register(MaterialNodeGroup group) noexcept {
    using Outcome = Result<MaterialNodeRegistration>;
    if (auto valid = ValidateGroup(group); !valid) {
        return Outcome::Failure(valid.Error());
    }

    uint64 id = 0;
    SharedPtr<const MaterialNodeSnapshot> released;
    {
        platform::LockGuard lock(mutex_);
        for (const Span<const MaterialNodeDefinition> list : group.definitions) {
            for (const MaterialNodeDefinition& definition : list) {
                bool taken = FindInGroup(BuiltinMaterialNodeGroups(), definition.type) != nullptr;
                for (const Entry& entry : entries_) {
                    taken =
                        taken || FindInGroup(entry.group.definitions, definition.type) != nullptr;
                }

                if (taken) {
                    return Outcome::Failure(ErrorCode::AlreadyExists);
                }
            }
        }

        for (const MaterialCustomOutputKind& kind : group.customOutputs) {
            bool taken = FindOutputName(BuiltinMaterialCustomOutputs(), kind) != nullptr;
            for (const Entry& entry : entries_) {
                taken = taken || FindOutputName(entry.group.customOutputs, kind) != nullptr ||
                        (!kind.assetField.IsEmpty() &&
                         FindPhysicalMaterialOutput(entry.group.customOutputs) != nullptr);
            }

            if (taken) {
                return Outcome::Failure(ErrorCode::AlreadyExists);
            }
        }

        if (auto pushed = entries_.TryPushBack(Entry{nextId_, Move(group)}); !pushed) {
            return Outcome::Failure(pushed.Error());
        }

        id = nextId_++;
        released = Invalidate();
    }

    released.Reset();
    Notify();
    return Outcome::Success(MaterialNodeRegistration(*this, id));
}

void MaterialNodeLibrary::Unregister(uint64 id) noexcept {
    MaterialNodeGroup group;
    SharedPtr<const MaterialNodeSnapshot> released;
    {
        platform::LockGuard lock(mutex_);
        for (usize index = 0; index < entries_.Size(); ++index) {
            if (entries_[index].id == id) {
                group = Move(entries_[index].group);
                // 있는 자리를 빼는 것이라 실패하지 않는다.
                (void)entries_.TryRemoveAt(index);
                break;
            }
        }

        released = Invalidate();
    }

    released.Reset();
    Notify();
    // group의 lease는 여기서 돌려준다(lock 밖, 구독자가 옛 스냅숏을 놓은 뒤).
}

SharedPtr<const MaterialNodeSnapshot> MaterialNodeLibrary::Invalidate() noexcept {
    ++revision_;
    return Move(snapshot_);
}

void MaterialNodeLibrary::Notify() noexcept {
    platform::LockGuard lock(listenerMutex_);
    for (MaterialNodeLibraryListener* listener = listeners_; listener != nullptr;
         listener = listener->next_) {
        listener->callback_(listener->context_);
    }
}

} // namespace rocks::material
