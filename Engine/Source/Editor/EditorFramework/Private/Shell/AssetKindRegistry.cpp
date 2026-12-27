#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetKindMenuNames.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>

#include <Core/Diagnostics/Log.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>

namespace rocks::editor {

namespace {

// 부모 사슬을 걷는 단계 상한이다(등록부가 순환을 거절하지만 깨진 스키마에서 멈추지 않게).
constexpr uint32 AssetKindBaseWalkLimit = 64;

// 종류 메뉴 소유자 이름이다(로그용).
constexpr StringView AssetKindMenuOwnerName = "AssetKinds";

} // namespace

AssetKindRegistry::AssetKindRegistry(Allocator& allocator, TypeRegistry* types) noexcept
    : allocator_(allocator), entries_(allocator), creations_(allocator), types_(types) {
}

AssetKindRegistry::~AssetKindRegistry() noexcept {
    const usize held = entries_.Size() + creations_.Size() + (fallbackHandle_ != 0 ? 1 : 0);
    if (held != 0) {
        Log::Error(LogEditorFramework,
                   "The asset kind registry ended with {Count} registrations still held", held);
    }

    if (menus_ != nullptr) {
        Log::Error(LogEditorFramework,
                   "The asset kind registry ended with its menus still attached");
    }
}

void AssetKindRegistry::SetTypes(TypeRegistry* types) noexcept {
    types_ = types;
    // Find 결과(조상 타입 찾기)가 바뀌므로 형식 칸 캐시가 다시 풀게 한다.
    ++revision_;
    SyncMenus();
}

void AssetKindRegistry::AttachMenus(MenuRegistry* menus) noexcept {
    menuOwner_.Reset();
    menus_ = menus;
    SyncMenus();
}

Result<void> AssetKindRegistry::MenuName(TypeId type, String& out) const noexcept {
    const AssetKindDesc* kind = Find(type);
    if (kind == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return KindMenuName(kind->type, out);
}

TypeId AssetKindRegistry::CommonKindType(Span<const TypeId> types) const noexcept {
    if (types.Size() == 0) {
        return TypeId{};
    }

    TypeId current = types[0];
    for (uint32 step = 0; step < AssetKindBaseWalkLimit && current != TypeId{}; ++step) {
        if (FindExact(current) != nullptr) {
            bool common = true;
            for (usize at = 1; at < types.Size() && common; ++at) {
                common = IsSameOrDerived(types[at], current);
            }

            if (common) {
                return current;
            }
        }

        if (types_ == nullptr) {
            return TypeId{};
        }

        auto lease = types_->Acquire(current);
        if (!lease) {
            return TypeId{};
        }

        current = lease.Value().Schema().baseType;
    }

    return TypeId{};
}

Result<AssetKindToken> AssetKindRegistry::Register(AssetKindDesc&& desc) noexcept {
    if (desc.type == TypeId{} || desc.displayName.IsEmpty() || desc.placement.IsPartial()) {
        return Result<AssetKindToken>::Failure(ErrorCode::InvalidArgument);
    }

    if (FindExact(desc.type) != nullptr) {
        return Result<AssetKindToken>::Failure(ErrorCode::AlreadyExists);
    }

    const uint64 handle = nextHandle_++;
    Entry entry{.handle = handle, .desc = Move(desc)};
    if (auto pushed = entries_.TryPushBack(Move(entry)); !pushed) {
        return Result<AssetKindToken>::Failure(pushed.Error());
    }

    ++revision_;
    SyncMenus();
    return Result<AssetKindToken>::Success(AssetKindToken(*this, handle));
}

const AssetKindDesc* AssetKindRegistry::Find(TypeId type) const noexcept {
    TypeId current = type;
    for (uint32 step = 0; step < AssetKindBaseWalkLimit && current != TypeId{}; ++step) {
        if (const AssetKindDesc* found = FindExact(current)) {
            return found;
        }

        if (types_ == nullptr) {
            return nullptr;
        }

        auto lease = types_->Acquire(current);
        if (!lease) {
            return nullptr;
        }

        current = lease.Value().Schema().baseType;
    }

    return nullptr;
}

const AssetKindDesc* AssetKindRegistry::FindExact(TypeId type) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.desc.type == type) {
            return &entry.desc;
        }
    }

    return nullptr;
}

Result<AssetKindToken> AssetKindRegistry::SetFallbackOpener(AssetOpener&& open,
                                                            ModuleLease lease) noexcept {
    if (!open.IsBound()) {
        return Result<AssetKindToken>::Failure(ErrorCode::InvalidArgument);
    }

    if (fallbackHandle_ != 0) {
        return Result<AssetKindToken>::Failure(ErrorCode::AlreadyExists);
    }

    fallback_ = Move(open);
    fallbackLease_ = Move(lease);
    fallbackHandle_ = nextHandle_++;
    ++revision_;
    return Result<AssetKindToken>::Success(AssetKindToken(*this, fallbackHandle_));
}

const AssetOpener* AssetKindRegistry::OpenerFor(TypeId type) const noexcept {
    const AssetKindDesc* kind = Find(type);
    if (kind == nullptr) {
        return nullptr;
    }

    if (kind->open.IsBound()) {
        return &kind->open;
    }

    return fallback_.IsBound() ? &fallback_ : nullptr;
}

bool AssetKindRegistry::CanCreate(TypeId type) const noexcept {
    const AssetKindDesc* kind = FindExact(type);
    return kind != nullptr && kind->create.IsBound();
}

Result<AssetId> AssetKindRegistry::Create(const AssetCreateArgs& args) noexcept {
    const AssetKindDesc* kind = FindExact(args.type);
    if (kind == nullptr || !kind->create.IsBound()) {
        return Result<AssetId>::Failure(ErrorCode::NotFound);
    }

    return kind->create.Execute(args);
}

Result<AssetKindToken> AssetKindRegistry::RegisterCreation(AssetCreationDesc&& desc) noexcept {
    if (desc.type == TypeId{} || desc.displayName.IsEmpty() || desc.defaultName.IsEmpty() ||
        desc.create.IsBound() == desc.begin.IsBound()) {
        return Result<AssetKindToken>::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 handle = nextHandle_++;
    Creation creation{.id = handle, .desc = Move(desc)};
    if (auto pushed = creations_.TryPushBack(Move(creation)); !pushed) {
        return Result<AssetKindToken>::Failure(pushed.Error());
    }

    ++revision_;
    return Result<AssetKindToken>::Success(AssetKindToken(*this, handle));
}

const AssetKindRegistry::Creation* AssetKindRegistry::FindCreation(uint64 id) const noexcept {
    for (const Creation& creation : creations_) {
        if (creation.id == id) {
            return &creation;
        }
    }

    return nullptr;
}

bool AssetKindRegistry::CanOpen(TypeId type) const noexcept {
    return OpenerFor(type) != nullptr;
}

Result<void> AssetKindRegistry::Open(TypeId type, AssetId id) noexcept {
    const AssetOpener* open = OpenerFor(type);
    if (open == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return open->Execute(id);
}

const AssetPreview* AssetKindRegistry::Preview(TypeId type) const noexcept {
    const AssetKindDesc* kind = Find(type);
    return kind != nullptr && kind->preview.IsBound() ? &kind->preview : nullptr;
}

const AssetPlacement* AssetKindRegistry::Placement(TypeId type) const noexcept {
    const AssetKindDesc* kind = Find(type);
    return kind != nullptr && kind->placement.IsSet() ? &kind->placement : nullptr;
}

void AssetKindRegistry::Release(uint64 handle) noexcept {
    if (handle != 0 && handle == fallbackHandle_) {
        fallback_ = {};
        fallbackLease_ = {};
        fallbackHandle_ = 0;
        ++revision_;
        return;
    }

    for (usize at = 0; at < creations_.Size(); ++at) {
        if (creations_[at].id == handle) {
            (void)creations_.TryRemoveAt(at);
            ++revision_;
            return;
        }
    }

    for (usize at = 0; at < entries_.Size(); ++at) {
        if (entries_[at].handle == handle) {
            (void)entries_.TryRemoveAt(at);
            ++revision_;
            SyncMenus();
            return;
        }
    }
}

const AssetKindDesc* AssetKindRegistry::FindAncestor(TypeId type) const noexcept {
    if (types_ == nullptr) {
        return nullptr;
    }

    auto lease = types_->Acquire(type);
    if (!lease) {
        return nullptr;
    }

    const TypeId base = lease.Value().Schema().baseType;
    return base != TypeId{} ? Find(base) : nullptr;
}

bool AssetKindRegistry::IsSameOrDerived(TypeId type, TypeId ancestor) const noexcept {
    TypeId current = type;
    for (uint32 step = 0; step < AssetKindBaseWalkLimit && current != TypeId{}; ++step) {
        if (current == ancestor) {
            return true;
        }

        if (types_ == nullptr) {
            return false;
        }

        auto lease = types_->Acquire(current);
        if (!lease) {
            return false;
        }

        current = lease.Value().Schema().baseType;
    }

    return false;
}

Result<void> AssetKindRegistry::KindMenuName(TypeId kindType, String& out) const noexcept {
    if (types_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto lease = types_->Acquire(kindType);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const auto& schema = lease.Value().Schema();
    const Span<const char> tool = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
    if (auto assigned = out.TryAssign(AssetContextMenuPrefix); !assigned) {
        return assigned;
    }

    return out.TryAppend(StringView(tool.Data(), tool.Size()));
}

void AssetKindRegistry::SyncMenus() noexcept {
    menuOwner_.Reset();
    if (menus_ == nullptr || types_ == nullptr) {
        return;
    }

    auto owner = menus_->CreateOwner(AssetKindMenuOwnerName);
    if (!owner) {
        Log::Warning(LogEditorFramework,
                     "The asset kind menus could not be registered: no menu owner ({Error})",
                     ErrorCodeName(owner.Error()));
        return;
    }

    menuOwner_ = Move(owner.Value());
    String name(allocator_);
    String parent(allocator_);
    for (const Entry& entry : entries_) {
        if (auto named = KindMenuName(entry.desc.type, name); !named) {
            Log::Warning(
                LogEditorFramework,
                "An asset kind menu name could not be formed from the type schema ({Error})",
                ErrorCodeName(named.Error()));
            continue;
        }

        const AssetKindDesc* ancestor = FindAncestor(entry.desc.type);
        Result<void> done = ancestor != nullptr ? KindMenuName(ancestor->type, parent)
                                                : parent.TryAssign(AssetContextMenuBase);
        if (done) {
            done = menus_->RegisterMenu(menuOwner_, name.View(),
                                        {.kind = MenuKind::Menu, .parent = parent.View()});
        }

        if (!done) {
            Log::Warning(LogEditorFramework,
                         "The asset kind menu {Menu} could not be registered ({Error})",
                         name.View(), ErrorCodeName(done.Error()));
        }
    }
}

} // namespace rocks::editor
