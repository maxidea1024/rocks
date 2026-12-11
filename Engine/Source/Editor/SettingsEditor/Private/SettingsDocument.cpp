#include "SettingsDocument.h"

#include <Object/RuntimeTypeOps.h>
#include <SettingsEditor/SettingsSectionObject.generated.h>

namespace rocks::editor {

SettingsDocument::SettingsDocument(Allocator& allocator, ObjectRegistry& objects) noexcept
    : EditDocument(allocator, editing_), objects_(objects),
      editing_(allocator, objects, objects.OwnerAccess()), proxies_(allocator) {
}

SettingsDocument::~SettingsDocument() {
    Stop();
    // 대리 객체 root를 놓는다(값 사본·lease는 Registry 종료가 객체와 함께 버린다).
    proxies_.Clear();
}

Result<void> SettingsDocument::Start() noexcept {
    if (!editing_.IsStarted()) {
        if (auto started = editing_.Start(); !started) {
            return started;
        }
    }

    return EditDocument::Start();
}

bool SettingsDocument::Contains(ObjectHandle object) const noexcept {
    return Find(object) != nullptr;
}

Result<void> SettingsDocument::CheckEdit(Span<const ObjectHandle> targets, PropertyPath path,
                                         const FieldValue& value) const noexcept {
    (void)value;
    for (const ObjectHandle target : targets) {
        const Proxy* proxy = Find(target);
        if (proxy == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (!proxy->writable) {
            return Result<void>::Failure(ErrorCode::PermissionDenied);
        }

        if (auto allowed = CheckMember(*proxy, path); !allowed) {
            return allowed;
        }
    }

    return Result<void>::Success();
}

Result<void> SettingsDocument::CheckMember(const Proxy& proxy, PropertyPath path) const noexcept {
    // value 통째 쓰기(담긴 형 바꾸기·비우기)는 받지 않는다 — 절의 형은 설정 struct로 고정이다.
    if (path.steps.Size() < 2) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    if (proxy.container != SettingsContainer::EditorPreferences) {
        return Result<void>::Success();
    }

    // Editor Preferences는 사용자 층에 쓴다 — UserConfig 멤버만 받는다(31.4 세부 6).
    const Guid member = path.steps[1].fieldId;
    for (const SettingsFieldSchema& field : proxy.schema->fields) {
        if (field.field == member) {
            return HasFlag(field.flags, SettingsFieldFlags::UserConfig)
                       ? Result<void>::Success()
                       : Result<void>::Failure(ErrorCode::PermissionDenied);
        }
    }

    return Result<void>::Failure(ErrorCode::PermissionDenied);
}

Result<ObjectHandle> SettingsDocument::Open(const SettingsCatalogSection& section,
                                            const void* configValue, bool writable) noexcept {
    if (const Proxy* existing = FindType(section.type)) {
        return Result<ObjectHandle>::Success(existing->root.Handle());
    }

    if (configValue == nullptr || section.schema == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    auto lease = objects_.Types().AcquireValueType(section.type, TypeKind::Struct);
    if (!lease) {
        return Result<ObjectHandle>::Failure(lease.Error());
    }

    if (lease.Value().StructOps().copy == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::Unsupported);
    }

    if (auto reserved = proxies_.TryReserve(proxies_.Size() + 1); !reserved) {
        return Result<ObjectHandle>::Failure(reserved.Error());
    }

    const ObjectAccessContext access = objects_.OwnerAccess();
    auto made =
        objects_.NewObject<SettingsSectionObject>(access, TypeIdOf<SettingsSectionObject>());
    if (!made) {
        return Result<ObjectHandle>::Failure(made.Error());
    }

    const ObjectHandle object = made.Value().Handle();
    Proxy proxy{.type = section.type,
                .container = section.container,
                .branch = section.branch,
                .section = section.section,
                .schema = section.schema,
                .lease = Move(lease.Value()),
                .root = Move(made.Value()),
                .writable = writable};
    auto filled = [&]() noexcept -> Result<void> {
        auto borrow = objects_.ResolveForWrite<SettingsSectionObject>(access, object);
        if (!borrow) {
            return Result<void>::Failure(borrow.Error());
        }

        auto target = borrow.Value().Get();
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        auto type = proxy.lease.Clone();
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        InstancedStruct<>& value = target.Value()->value;
        if (auto emplaced = value.Emplace(Move(type.Value()), objects_.ObjectAllocator());
            !emplaced) {
            return emplaced;
        }

        return proxy.lease.StructOps().copy(value.Data(), configValue, objects_.ObjectAllocator());
    }();
    if (!filled) {
        proxy.root.Reset();
        (void)objects_.RequestDestroy(access, object);
        return Result<ObjectHandle>::Failure(filled.Error());
    }

    (void)proxies_.TryPushBack(Move(proxy));
    return Result<ObjectHandle>::Success(object);
}

Result<void> SettingsDocument::Reload(const Proxy& proxy, const void* configValue) noexcept {
    Borrow<SettingsSectionObject> borrow;
    auto value = ValueOf(proxy, borrow);
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    return proxy.lease.StructOps().copy(value.Value(), configValue, objects_.ObjectAllocator());
}

Result<void*> SettingsDocument::ValueOf(const Proxy& proxy,
                                        Borrow<SettingsSectionObject>& out) noexcept {
    auto borrow = objects_.ResolveForWrite<SettingsSectionObject>(objects_.OwnerAccess(),
                                                                  proxy.root.Handle());
    if (!borrow) {
        return Result<void*>::Failure(borrow.Error());
    }

    auto target = borrow.Value().Get();
    if (!target) {
        return Result<void*>::Failure(target.Error());
    }

    void* data = target.Value()->value.Data();
    if (data == nullptr) {
        return Result<void*>::Failure(ErrorCode::InvalidArgument);
    }

    out = Move(borrow.Value());
    return Result<void*>::Success(data);
}

const SettingsDocument::Proxy* SettingsDocument::Find(ObjectHandle object) const noexcept {
    for (const Proxy& proxy : proxies_) {
        if (proxy.root.Handle() == object) {
            return &proxy;
        }
    }

    return nullptr;
}

const SettingsDocument::Proxy* SettingsDocument::FindType(TypeId type) const noexcept {
    for (const Proxy& proxy : proxies_) {
        if (proxy.type == type) {
            return &proxy;
        }
    }

    return nullptr;
}

} // namespace rocks::editor
