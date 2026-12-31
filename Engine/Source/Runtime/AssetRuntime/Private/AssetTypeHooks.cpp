#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/DuplicatedTextId.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>

// 에셋 타입 hook 표 구현이다(Docs/Design/AssetSystem 7.1절 15 — A2c1).
namespace rocks {

namespace {

constexpr LogCategory LogAssetTypeHooks{"AssetTypeHooks"};

// AssetId 표준 문자열(36자)을 담는 칸이다.
constexpr usize AssetTagIdBytes = 40;

} // namespace

Result<void> AssetTagSink::Add(StringView key, StringView value) noexcept {
    return IsDerivedAssetTagKey(key) ? Result<void>::Failure(ErrorCode::InvalidArgument)
                                     : Insert(key, value);
}

Result<void> AssetTagSink::Insert(StringView key, StringView value) noexcept {
    // 형식 검사는 WritePackageTags와 같은 규칙이다(한 쌍을 써 보아 판정한다 — 규칙을 한 곳에 둔다).
    const PackageTagInput one[] = {{key, value}};
    if (auto written = WritePackageTags(tags_.GetAllocator(), one); !written) {
        return Result<void>::Failure(written.Error());
    }

    // (키, 값) 순으로 둔다 — 같은 쌍 찾기·삽입 자리가 이분 찾기다.
    auto before = [](const PackageTag& tag, const PackageTagInput& input) noexcept {
        const int compared = StringView::CompareBytes(tag.key.View(), input.key);
        return compared != 0 ? compared < 0
                             : StringView::CompareBytes(tag.value.View(), input.value) < 0;
    };
    const PackageTagInput input{key, value};
    const usize at = algo::LowerBound(tags_.View(), input, before);
    if (at < tags_.Size() && tags_[at].key.View() == key && tags_[at].value.View() == value) {
        return Result<void>::Success();
    }

    PackageTag tag(tags_.GetAllocator());
    if (auto assigned = tag.key.TryAssign(key); !assigned) {
        return assigned;
    }

    if (auto assigned = tag.value.TryAssign(value); !assigned) {
        return assigned;
    }

    return tags_.TryInsert(Move(tag), at);
}

Result<void> AssetTagSink::AddAsset(StringView key, AssetId asset) noexcept {
    if (asset.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    char storage[AssetTagIdBytes];
    FixedStringBuilder text{Span<char>(storage)};
    if (auto formatted = text.TryAppendFormat("{}", Shown(asset)); !formatted) {
        return formatted;
    }

    return Add(key, text.View());
}

AssetId AssetTagSink::Shown(AssetId asset) const noexcept {
    // 원본 자신이 먼저다(writer의 Soft 값 규칙과 같다).
    return !source_.IsNull() && asset == source_ ? self_ : RemapPackageAssetId(remap_, asset);
}

Result<Array<uint8>> AssetTagSink::Write(Allocator& allocator) const noexcept {
    Array<PackageTagInput> inputs(allocator);
    if (auto reserved = inputs.TryReserve(tags_.Size()); !reserved) {
        return Result<Array<uint8>>::Failure(reserved.Error());
    }

    for (const PackageTag& tag : tags_) {
        (void)inputs.TryPushBack(PackageTagInput{tag.key.View(), tag.value.View()});
    }

    return WritePackageTags(allocator, inputs.View());
}

Result<void> AssetDependencySink::Add(AssetId asset) noexcept {
    if (asset.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize at = 0;
    while (at < dependencies_.Size() && GuidLess(dependencies_[at].asset.value, asset.value)) {
        ++at;
    }

    if (at < dependencies_.Size() && dependencies_[at].asset == asset) {
        return Result<void>::Success();
    }

    PackageDependencyEntry entry;
    entry.asset = asset;
    entry.kind = PackageDependencyKind::Build;
    return dependencies_.TryInsert(entry, at);
}

Result<void> AssetTypeHookContext::CallBaseTags(AssetTagSink& sink) const noexcept {
    auto entry = table.Find(hookType, AssetTypeHookTable::HookKind::Tags, true);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    if (entry.Value() == nullptr) {
        return Result<void>::Success();
    }

    const AssetTypeHookContext next{registry, access, object, entry.Value()->type,
                                    table,    types,  asset,  group};
    return entry.Value()->hooks.tags(next, sink);
}

Result<void>
AssetTypeHookContext::CallBaseBuildDependencies(AssetDependencySink& sink) const noexcept {
    auto entry = table.Find(hookType, AssetTypeHookTable::HookKind::BuildDependencies, true);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    if (entry.Value() == nullptr) {
        return Result<void>::Success();
    }

    const AssetTypeHookContext next{registry, access, object, entry.Value()->type,
                                    table,    types,  asset,  group};
    return entry.Value()->hooks.buildDependencies(next, sink);
}

Result<void> AssetTypeHookContext::CallBaseNormalizeSettings(
    Span<const StringView> assignedFields) const noexcept {
    auto entry = table.Find(hookType, AssetTypeHookTable::HookKind::NormalizeSettings, true);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    if (entry.Value() == nullptr) {
        return Result<void>::Success();
    }

    const AssetTypeHookContext next{registry, access, object, entry.Value()->type,
                                    table,    types,  asset,  group};
    return entry.Value()->hooks.normalizeSettings(next, assignedFields);
}

Result<void>
AssetTypeHookContext::CallBaseRebuildSource(Span<const StringView> assignedFields,
                                            AssetSourceRebuildSink& sink) const noexcept {
    auto entry = table.Find(hookType, AssetTypeHookTable::HookKind::RebuildSource, true);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    if (entry.Value() == nullptr) {
        return Result<void>::Success();
    }

    const AssetTypeHookContext next{registry, access, object, entry.Value()->type,
                                    table,    types,  asset,  group};
    return entry.Value()->hooks.rebuildSource(next, assignedFields, sink);
}

AssetTypeHookRegistration::AssetTypeHookRegistration(AssetTypeHookRegistration&& other) noexcept
    : table_(other.table_), type(other.type), kind(other.kind) {
    other.table_ = nullptr;
}

AssetTypeHookRegistration&
AssetTypeHookRegistration::operator=(AssetTypeHookRegistration&& other) noexcept {
    if (this != &other) {
        Release();
        table_ = other.table_;
        type = other.type;
        kind = other.kind;
        other.table_ = nullptr;
    }

    return *this;
}

AssetTypeHookRegistration::~AssetTypeHookRegistration() {
    Release();
}

void AssetTypeHookRegistration::Release() noexcept {
    if (table_ != nullptr) {
        table_->Remove(type, kind);
        table_ = nullptr;
    }
}

AssetTypeHookTable::AssetTypeHookTable(Allocator& allocator, TypeRegistry& types) noexcept
    : types_(&types), entries_(allocator) {
}

AssetTypeHookTable::~AssetTypeHookTable() {
    // 남은 등록 handle의 Release가 해제된 표를 쓰게 된다(수명 계약 위반).
    if (!entries_.IsEmpty()) {
        platform::Fatal("AssetTypeHookTable destroyed with live registrations");
    }
}

Result<AssetTypeHookRegistration> AssetTypeHookTable::Register(TypeId type,
                                                               AssetTypeHooks hooks) noexcept {
    using Out = AssetTypeHookRegistration;
    const bool anyHook = hooks.tags != nullptr || hooks.buildDependencies != nullptr ||
                         hooks.normalizeSettings != nullptr || hooks.rebuildSource != nullptr ||
                         hooks.duplicate != nullptr || hooks.duplicateRecord != nullptr ||
                         hooks.reissueTexts != nullptr || hooks.valueGraphRepresentative;
    const bool extension = hooks.extension != nullptr;
    // 확장 항목은 확장과 종류가 함께 있고 hook 칸이 없다(hook 조회와 섞이지 않는다).
    if (type == TypeId{} || extension != (hooks.extensionKind != Guid{}) ||
        (extension && anyHook) || (!extension && !anyHook)) {
        return Result<Out>::Failure(ErrorCode::InvalidArgument);
    }

    for (const Entry& entry : entries_) {
        if (entry.type == type && entry.hooks.extensionKind == hooks.extensionKind) {
            return Result<Out>::Failure(ErrorCode::AlreadyExists);
        }
    }

    if (auto pushed = entries_.TryPushBack(Entry{type, hooks}); !pushed) {
        return Result<Out>::Failure(pushed.Error());
    }

    AssetTypeHookRegistration registration;
    registration.table_ = this;
    registration.type = type;
    registration.kind = hooks.extensionKind;
    return Result<Out>::Success(Move(registration));
}

const void* AssetTypeHookTable::FindExtension(TypeId type, Guid kind) const noexcept {
    if (kind == Guid{}) {
        return nullptr;
    }

    for (const Entry& entry : entries_) {
        if (entry.type == type && entry.hooks.extensionKind == kind) {
            return entry.hooks.extension;
        }
    }

    return nullptr;
}

Result<const void*> AssetTypeHookTable::FindNearestExtension(TypeId type,
                                                             Guid kind) const noexcept {
    TypeId current = type;
    while (current != TypeId{}) {
        if (const void* found = FindExtension(current, kind)) {
            return Result<const void*>::Success(found);
        }

        auto lease = types_->Acquire(current);
        if (!lease) {
            return Result<const void*>::Failure(lease.Error());
        }

        current = lease.Value().Schema().baseType;
    }

    return Result<const void*>::Success(nullptr);
}

Result<void> AssetTypeHookTable::CollectExtensions(Guid kind,
                                                   Array<const void*>& out) const noexcept {
    if (kind == Guid{}) {
        return Result<void>::Success();
    }

    const usize before = out.Size();
    for (const Entry& entry : entries_) {
        if (entry.hooks.extensionKind != kind) {
            continue;
        }

        if (auto added = out.TryPushBack(entry.hooks.extension); !added) {
            while (out.Size() > before) {
                (void)out.TryPopBack();
            }

            return added;
        }
    }

    return Result<void>::Success();
}

void AssetTypeHookTable::Remove(TypeId type, Guid kind) noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].type == type && entries_[index].hooks.extensionKind == kind) {
            (void)entries_.TryRemoveAt(index);
            return;
        }
    }
}

bool AssetTypeHookTable::HasHook(const AssetTypeHooks& hooks, HookKind kind) noexcept {
    switch (kind) {
    case HookKind::Tags:
        return hooks.tags != nullptr;
    case HookKind::BuildDependencies:
        return hooks.buildDependencies != nullptr;
    case HookKind::NormalizeSettings:
        return hooks.normalizeSettings != nullptr;
    case HookKind::RebuildSource:
        return hooks.rebuildSource != nullptr;
    case HookKind::ValueGraph:
        return hooks.valueGraphRepresentative;
    case HookKind::Duplicate:
        return hooks.duplicate != nullptr;
    case HookKind::DuplicateRecord:
        return hooks.duplicateRecord != nullptr;
    case HookKind::TextReissue:
        return hooks.reissueTexts != nullptr;
    }

    return false;
}

Result<const AssetTypeHookTable::Entry*> AssetTypeHookTable::Find(TypeId start, HookKind kind,
                                                                  bool skipStart) const noexcept {
    using Out = const Entry*;
    TypeId current = start;
    bool skip = skipStart;
    while (current != TypeId{}) {
        for (const Entry& entry : entries_) {
            if (!skip && entry.type == current && HasHook(entry.hooks, kind)) {
                return Result<Out>::Success(&entry);
            }
        }

        skip = false;
        auto lease = types_->Acquire(current);
        if (!lease) {
            return Result<Out>::Failure(lease.Error());
        }

        current = lease.Value().Schema().baseType;
    }

    return Result<Out>::Success(nullptr);
}

Result<void> AssetTypeHookTable::PrepareDuplicate(ObjectRegistry& registry,
                                                  const ObjectAccessContext& access,
                                                  ObjectHandle object, TypeId type, AssetId asset,
                                                  AssetDuplicateSink& sink,
                                                  AssetDuplicateGroup* group) const noexcept {
    auto entry = Find(type, HookKind::Duplicate, false);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    if (entry.Value() == nullptr) {
        return Result<void>::Success();
    }

    const AssetTypeHookContext context{registry, access,  object, entry.Value()->type,
                                       *this,    *types_, asset,  group};
    return entry.Value()->hooks.duplicate(context, sink);
}

Result<void> AssetTypeHookTable::PrepareTextReissue(ObjectRegistry& registry,
                                                    const ObjectAccessContext& access,
                                                    ObjectHandle object, TypeId type, AssetId asset,
                                                    Span<const Guid> chosen,
                                                    AssetDuplicateSink& sink) const noexcept {
    if (chosen.IsEmpty() || !IsChosenTextIdList(chosen)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto entry = Find(type, HookKind::TextReissue, false);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    if (entry.Value() == nullptr) {
        // 리플렉션 그래프의 Text는 writer reissueTextIds가 바꾼다. 값 그래프 본문(bulk)은 writer가
        // 들여다보지 못하므로 hook 없이 성공하면 고른 id가 조용히 그대로 남는다.
        auto valueGraph = IsValueGraphRepresentative(type);
        if (!valueGraph) {
            return Result<void>::Failure(valueGraph.Error());
        }

        if (valueGraph.Value()) {
            Log::Error(LogAssetTypeHooks,
                       "Asset {Asset} has no text reissue hook; the texts in its value graph body "
                       "cannot be given new ids",
                       asset);
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        return Result<void>::Success();
    }

    const AssetTypeHookContext context{registry, access,  object, entry.Value()->type,
                                       *this,    *types_, asset};
    return entry.Value()->hooks.reissueTexts(context, chosen, sink);
}

Result<UniquePtr<AssetDuplicateRecord>>
AssetTypeHookTable::MakeDuplicateRecord(ObjectRegistry& registry, const ObjectAccessContext& access,
                                        ObjectHandle object, TypeId type, AssetId asset,
                                        AssetDuplicateGroup& group, Guid kind) const noexcept {
    using Out = UniquePtr<AssetDuplicateRecord>;
    auto entry = Find(type, HookKind::DuplicateRecord, false);
    if (!entry) {
        return Result<Out>::Failure(entry.Error());
    }

    if (entry.Value() == nullptr) {
        return Result<Out>::Failure(ErrorCode::NotFound);
    }

    const AssetTypeHookContext context{registry, access,  object, entry.Value()->type,
                                       *this,    *types_, asset,  &group};
    return entry.Value()->hooks.duplicateRecord(context, kind);
}

Result<bool> AssetTypeHookTable::IsValueGraphRepresentative(TypeId type) const noexcept {
    auto entry = Find(type, HookKind::ValueGraph, false);
    if (!entry) {
        return Result<bool>::Failure(entry.Error());
    }

    return Result<bool>::Success(entry.Value() != nullptr);
}

Result<void> AssetTypeHookTable::CollectTags(ObjectRegistry& registry,
                                             const ObjectAccessContext& access, ObjectHandle object,
                                             TypeId type, AssetId asset,
                                             AssetTagSink& sink) const noexcept {
    auto entry = Find(type, HookKind::Tags, false);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    if (entry.Value() == nullptr) {
        return Result<void>::Success();
    }

    const AssetTypeHookContext context{registry, access,  object, entry.Value()->type,
                                       *this,    *types_, asset};
    return entry.Value()->hooks.tags(context, sink);
}

Result<void> AssetTypeHookTable::CollectBuildDependencies(
    ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle object, TypeId type,
    AssetId asset, AssetDependencySink& sink) const noexcept {
    auto entry = Find(type, HookKind::BuildDependencies, false);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    if (entry.Value() == nullptr) {
        return Result<void>::Success();
    }

    const AssetTypeHookContext context{registry, access,  object, entry.Value()->type,
                                       *this,    *types_, asset};
    return entry.Value()->hooks.buildDependencies(context, sink);
}

Result<void>
AssetTypeHookTable::NormalizeSettings(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      ObjectHandle object, TypeId type, AssetId asset,
                                      Span<const StringView> assignedFields) const noexcept {
    auto entry = Find(type, HookKind::NormalizeSettings, false);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    if (entry.Value() == nullptr) {
        return Result<void>::Success();
    }

    const AssetTypeHookContext context{registry, access,  object, entry.Value()->type,
                                       *this,    *types_, asset};
    return entry.Value()->hooks.normalizeSettings(context, assignedFields);
}

Result<void> AssetTypeHookTable::RebuildSource(ObjectRegistry& registry,
                                               const ObjectAccessContext& access,
                                               ObjectHandle object, TypeId type, AssetId asset,
                                               Span<const StringView> assignedFields,
                                               AssetSourceRebuildSink& sink) const noexcept {
    auto entry = Find(type, HookKind::RebuildSource, false);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    if (entry.Value() == nullptr) {
        return Result<void>::Success();
    }

    const AssetTypeHookContext context{registry, access,  object, entry.Value()->type,
                                       *this,    *types_, asset};
    return entry.Value()->hooks.rebuildSource(context, assignedFields, sink);
}

} // namespace rocks
