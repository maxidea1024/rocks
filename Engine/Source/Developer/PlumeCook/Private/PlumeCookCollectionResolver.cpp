#include "PlumeCookCollectionResolver.h"

#include <AssetDatabase/ProjectLayout.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Material/ParameterCollection.generated.h>
#include <Material/ParameterCollection.h>
#include <Material/ParameterCollectionFlatten.h>
#include <Meta/GeneratedType.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Plume/PlumeCollectionLayout.h>
#include <Plume/PlumeLinkMaterialCollection.h>
#include <Plume/PlumeParameterCollection.generated.h>
#include <Plume/PlumeParameterCollection.h>
#include <Plume/PlumeParameterCollectionInstance.generated.h>
#include <Plume/PlumeParameterCollectionInstance.h>
#include <Plume/PlumeStoredParameter.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeCollectionTags.h>

#include "PlumeCookCollectionReads.h"
#include "PlumeCookLog.h"

// 쿠킹 컬렉션 찾기다(Docs/Design/Plume/12-GameplayIntegration/12.11-Pu11a1CollectionCompile.ko.md
// 12.11.4절·12.11.6절·12.11.9절).
namespace rocks {

namespace {

// 컬렉션 매개변수 이름의 첫 마디다(ASCII 대소문자 무시).
constexpr StringView CookCollectionHead = "NPC.";

// name이 "NPC.<space>.<이름>"(앞 두 마디 ASCII 대소문자 무시, 이름은 비지 않음)인가.
bool CookCollectionNameFits(StringView name, StringView space) noexcept {
    const usize head = CookCollectionHead.ByteCount();
    const usize prefix = head + space.ByteCount() + 1;
    return name.ByteCount() > prefix &&
           EqualsIgnoringAsciiCase(name.SliceBytes(0, head), CookCollectionHead) &&
           EqualsIgnoringAsciiCase(name.SliceBytes(head, space.ByteCount()), space) &&
           name.Data()[prefix - 1] == '.';
}

// 저장 타입 이름의 layout이다(모르는 타입이면 null). 오류: 이름 읽기 실패.
Result<const PlumeTypeLayout*> CookCollectionLayout(NamePool& names, Name type) noexcept {
    auto text = names.Acquire(type);
    if (!text) {
        return Result<const PlumeTypeLayout*>::Failure(text.Error());
    }

    auto found = PlumeTypeRegistry::Find(text.Value().View());
    return Result<const PlumeTypeLayout*>::Success(found ? PlumeTypeRegistry::Layout(found.Value())
                                                         : nullptr);
}

// 객체 표에 자리를 갖는 타입(객체·포트)인가(PlumeParameterArchive 규칙).
// 객체가 든 패키지의 AssetId다(찾지 못하면 null).
AssetId CookPackageOf(ObjectRegistry& registry, const ObjectAccessContext& access,
                      ObjectHandle object) noexcept {
    auto outermost = registry.GetOutermost(access, object);
    if (!outermost) {
        return AssetId{};
    }

    auto package = registry.Resolve<Package>(access, outermost.Value());
    auto pointer = package ? package.Value().Get() : Result<Package*>::Failure(package.Error());
    return pointer ? pointer.Value()->Id() : AssetId{};
}

bool CookCollectionHoldsObject(const PlumeTypeLayout* layout) noexcept {
    return layout != nullptr && (layout->typeClass == PlumeTypeClass::Object ||
                                 layout->typeClass == PlumeTypeClass::DataPort);
}

// 기본 인스턴스의 객체 override 하나다.
struct CookCollectionOverride {
    Name name;
    ObjectHandle object;
};

} // namespace

PlumeCookCollectionResolver::PlumeCookCollectionResolver(
    Allocator& allocator, ObjectRegistry& registry, const ObjectAccessContext& access,
    CookDependencyOpener& opener, AssetId owner, const AssetIndex* index,
    const AssetIndexEntry* ownerEntry, Span<const AssetId> excluded) noexcept
    : allocator_(&allocator), registry_(&registry), access_(access), opener_(&opener),
      owner_(owner), index_(index), ownerEntry_(ownerEntry), excluded_(excluded),
      opened_(allocator), ports_(allocator), logged_(allocator) {
}

Result<void> PlumeCookCollectionResolver::Open(const PlumeCookCollectionReads& reads) noexcept {
    allMarked_ = reads.allMarked;
    if (index_ == nullptr || ownerEntry_ == nullptr) {
        return Result<void>::Success();
    }

    for (const String& space : reads.spaces) {
        if (auto opened = OpenOne(space.View()); !opened) {
            return opened;
        }
    }

    return Result<void>::Success();
}

Result<void> PlumeCookCollectionResolver::OpenOne(StringView space) noexcept {
    auto added = opened_.TryEmplaceBack(*allocator_);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    Opened& entry = *added.Value();
    if (auto copied = entry.space.TryAppend(space); !copied) {
        return copied;
    }

    // 1) 색인에서 찾는다(같은 id의 항목 여럿은 한 번). 항목 포인터는 열기 전에만 쓴다.
    Array<const AssetIndexEntry*> found(*allocator_);
    if (auto listed = index_->FindByTag(PlumeCollectionNamespaceTagKey, space, found); !listed) {
        return listed;
    }

    Array<const AssetIndexEntry*> unique(*allocator_);
    for (const AssetIndexEntry* candidate : found) {
        bool seen = false;
        for (const AssetIndexEntry* earlier : unique) {
            seen = seen || earlier->id == candidate->id;
        }

        if (!seen) {
            if (auto pushed = unique.TryPushBack(candidate); !pushed) {
                return pushed;
            }
        }
    }

    if (unique.IsEmpty()) {
        entry.error = ErrorCode::NotFound;
        return Result<void>::Success();
    }

    if (unique.Size() > 1) {
        entry.error = ErrorCode::AlreadyExists;
        for (const AssetIndexEntry* candidate : unique) {
            Log::Error(LogPlumeCook,
                       "Plume system {System} reads parameter collection namespace {Namespace}, "
                       "which more than one collection has: {Collection}",
                       owner_, space, candidate->path.View());
        }

        return Result<void>::Success();
    }

    // 2) 참조 방향과 쿠킹에서 뺀 에셋(쿠커의 CrossMountReference와 같은 규칙).
    const AssetIndexEntry& target = *unique[0];
    const AssetId id = target.id;
    for (const AssetId excluded : excluded_) {
        if (excluded == id) {
            Log::Error(LogPlumeCook,
                       "Plume system {System} reads parameter collection {Collection}, which is "
                       "not cooked for this target",
                       owner_, target.path.View());
            entry.error = ErrorCode::CorruptData;
            return Result<void>::Success();
        }
    }

    if (!index_->CanReference(ownerEntry_->mount, id)) {
        Log::Error(LogPlumeCook,
                   "Plume system {System} reads parameter collection {Collection}, but {FromMount} "
                   "may not reference {ToMount}",
                   owner_, target.path.View(), index_->Layout().MountName(ownerEntry_->mount),
                   index_->Layout().MountName(target.mount));
        entry.error = ErrorCode::CorruptData;
        return Result<void>::Success();
    }

    // 3) 연다(다른 객체를 빌리지 않은 자리 — Open 계약). 메모리 부족은 쿠킹 실패로 전한다.
    AssetDiagnostic failure;
    auto package = opener_->Open(id, &failure);
    if (!package && package.Error() == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(package.Error());
    }

    entry.asset = id;
    if (!package) {
        Log::Error(LogPlumeCook,
                   "Plume system {System} could not open parameter collection {Collection} "
                   "({Error}, diagnostic {Code})",
                   owner_, id, ErrorCodeName(package.Error()), static_cast<uint32>(failure.code));
        entry.error = ErrorCode::CorruptData;
        return Result<void>::Success();
    }

    auto collection = registry_->FindChild(access_, package.Value(), "");
    if (!collection) {
        if (collection.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(collection.Error());
        }

        Log::Error(LogPlumeCook,
                   "Plume system {System}: parameter collection package {Collection} has no "
                   "representative asset ({Error})",
                   owner_, id, ErrorCodeName(collection.Error()));
        entry.error = ErrorCode::CorruptData;
        return Result<void>::Success();
    }

    entry.collection = collection.Value();
    if (auto read = ReadCollection(entry); !read) {
        return read;
    }

    if (entry.error == ErrorCode::None) {
        if (auto checked = CheckMaterialLink(entry); !checked) {
            return checked;
        }
    }

    return entry.error == ErrorCode::None ? ReadPorts(entry) : Result<void>::Success();
}

Result<void> PlumeCookCollectionResolver::ReadCollection(Opened& entry) noexcept {
    // 잘못된 컬렉션이다(12.11.4절 — Warning 로그에 원인).
    auto invalid = [&](StringView reason, StringView parameter) noexcept {
        Log::Warning(LogPlumeCook,
                     "Plume system {System}: parameter collection {Collection} is invalid: "
                     "{Reason} {Parameter}",
                     owner_, entry.asset, reason, parameter);
        entry.error = ErrorCode::CorruptData;
        entry.parameters.Clear();
        return Result<void>::Success();
    };

    NamePool* names = registry_->Names();
    if (names == nullptr) {
        return invalid("the registry has no name pool", "");
    }

    auto borrowed = registry_->Resolve<PlumeParameterCollection>(access_, entry.collection);
    if (!borrowed) {
        if (borrowed.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(borrowed.Error());
        }

        return invalid(borrowed.Error() == ErrorCode::TypeMismatch
                           ? StringView("the asset is not a Plume parameter collection")
                           : StringView("the asset could not be read"),
                       "");
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return invalid("the asset could not be read", "");
    }

    const PlumeParameterCollection& collection = *value.Value();
    if (collection.collectionNamespace.IsNone()) {
        return invalid("its namespace is empty", "");
    }

    auto spaceText = names->Acquire(collection.collectionNamespace);
    if (!spaceText) {
        return Result<void>::Failure(spaceText.Error());
    }

    const StringView space = spaceText.Value().View();
    for (usize index = 0; index < space.ByteCount(); ++index) {
        if (space.Data()[index] == '.') {
            return invalid("its namespace contains '.'", space);
        }
    }

    entry.collectionNamespace = collection.collectionNamespace;
    for (const PlumeStoredParameter& stored : collection.parameters) {
        auto nameText = names->Acquire(stored.name);
        if (!nameText) {
            return Result<void>::Failure(nameText.Error());
        }

        const StringView name = nameText.Value().View();
        if (!CookCollectionNameFits(name, space)) {
            return invalid("a parameter name does not start with NPC.<namespace>.:", name);
        }

        if (stored.isStatic) {
            return invalid("a parameter is static:", name);
        }

        auto typeText = names->Acquire(stored.type);
        if (!typeText) {
            return Result<void>::Failure(typeText.Error());
        }

        auto type = PlumeTypeRegistry::Find(typeText.Value().View());
        if (!type) {
            return invalid("a parameter type is not registered:", name);
        }

        for (const PlumeUserParameterDecl& earlier : entry.parameters) {
            if (earlier.name == stored.name) {
                return invalid("a parameter name appears twice:", name);
            }
        }

        if (auto pushed =
                entry.parameters.TryPushBack(PlumeUserParameterDecl{stored.name, type.Value()});
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> PlumeCookCollectionResolver::CheckMaterialLink(Opened& entry) noexcept {
    NamePool& names = *registry_->Names();
    auto borrowed = registry_->Resolve<PlumeParameterCollection>(access_, entry.collection);
    auto value = borrowed ? borrowed.Value().Get()
                          : Result<PlumeParameterCollection*>::Failure(borrowed.Error());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const PlumeParameterCollection& collection = *value.Value();
    const ObjectHandle material = collection.sourceMaterialCollection.Handle();
    if (material.IsNull()) {
        return Result<void>::Success();
    }

    // 1) 머티리얼 컬렉션과 base 사슬을 쿠킹 의존으로 연다(머티리얼만 바꿔도 다시 검사한다).
    AssetId materialAsset;
    ObjectHandle current = material;
    for (usize depth = 0; depth < MaxParameterCollectionChain && !current.IsNull(); ++depth) {
        const AssetId id = CookPackageOf(*registry_, access_, current);
        if (id == AssetId{}) {
            Log::Error(LogPlumeCook,
                       "Plume system {System}: the material collection of parameter collection "
                       "{Collection} is not in a package",
                       owner_, entry.asset);
            entry.error = ErrorCode::CorruptData;
            return Result<void>::Success();
        }

        if (depth == 0) {
            materialAsset = id;
        }

        AssetDiagnostic failure;
        if (auto opened = opener_->Open(id, &failure);
            !opened && opened.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(opened.Error());
        }

        auto link = registry_->Resolve<ParameterCollection>(access_, current);
        auto linkValue =
            link ? link.Value().Get() : Result<ParameterCollection*>::Failure(link.Error());
        current = linkValue ? linkValue.Value()->base.Handle() : ObjectHandle{};
    }

    // 2) 펼치고 레이아웃과 잇는다(런타임과 같은 함수 — 12.13.4절).
    FlattenedParameterCollection flat(*allocator_);
    if (auto flattened = FlattenParameterCollection(*registry_, access_, material, flat);
        !flattened) {
        if (flattened.Error() == ErrorCode::OutOfMemory) {
            return flattened;
        }

        Log::Error(LogPlumeCook,
                   "Plume system {System}: material collection {Material} of parameter collection "
                   "{Collection} could not be flattened ({Error})",
                   owner_, materialAsset, entry.asset, ErrorCodeName(flattened.Error()));
        entry.error = ErrorCode::CorruptData;
        return Result<void>::Success();
    }

    auto layout = PlumeCollectionLayout::Make(*allocator_, collection, entry.asset, names);
    if (!layout) {
        if (layout.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(layout.Error());
        }

        entry.error = ErrorCode::CorruptData;
        return Result<void>::Success();
    }

    Array<PlumeCollectionMaterialLink> links(*allocator_);
    Array<PlumeMaterialLinkIssue> issues(*allocator_);
    if (auto linked = PlumeLinkMaterialCollection(*layout.Value(), flat, names, links, &issues);
        !linked) {
        return linked;
    }

    // 3) 어긋남을 알린다.
    for (const PlumeMaterialLinkIssue& issue : issues) {
        auto text = names.Acquire(issue.material);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        const StringView kind = issue.vector ? StringView("Vector") : StringView("Scalar");
        switch (issue.kind) {
        case PlumeMaterialLinkIssueKind::TypeMismatch: {
            const PlumeCollectionLayoutEntry& parameter =
                layout.Value()->Entries()[static_cast<usize>(issue.entry)];
            Log::Error(LogPlumeCook,
                       "Plume collection {Collection} parameter {Name} is {Type} but material "
                       "collection {Material} gives it as {Kind}; refresh the collection from its "
                       "material collection",
                       entry.asset, parameter.name.View(), PlumeTypeRegistry::Name(parameter.type),
                       materialAsset, kind);
            entry.error = ErrorCode::CorruptData;
            break;
        }
        case PlumeMaterialLinkIssueKind::Missing:
            Log::Warning(LogPlumeCook,
                         "Plume collection {Collection} does not carry material parameter {Name} "
                         "of {Material}; scripts cannot read it until the collection is refreshed",
                         entry.asset, text.Value().View(), materialAsset);
            break;
        case PlumeMaterialLinkIssueKind::BothKinds:
            Log::Warning(
                LogPlumeCook,
                "Plume collection {Collection}: material parameter {Name} of {Material} is "
                "both a scalar and a vector; only the {Kind} one drives it",
                entry.asset, text.Value().View(), materialAsset, kind);
            break;
        }
    }

    if (entry.error != ErrorCode::None) {
        entry.parameters.Clear();
    }

    return Result<void>::Success();
}

Result<void> PlumeCookCollectionResolver::ReadPorts(const Opened& entry) noexcept {
    NamePool& names = *registry_->Names();
    auto borrowed = registry_->Resolve<PlumeParameterCollection>(access_, entry.collection);
    auto value = borrowed ? borrowed.Value().Get()
                          : Result<PlumeParameterCollection*>::Failure(borrowed.Error());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const PlumeParameterCollection& collection = *value.Value();
    // 1) 기본 인스턴스의 객체 override(객체 표 자리는 객체·포트 타입 override의 차례).
    Array<CookCollectionOverride> overrides(*allocator_);
    const ObjectHandle instanceHandle = collection.defaultInstance.Handle();
    if (!instanceHandle.IsNull()) {
        auto instanceBorrow =
            registry_->Resolve<PlumeParameterCollectionInstance>(access_, instanceHandle);
        auto instance =
            instanceBorrow
                ? instanceBorrow.Value().Get()
                : Result<PlumeParameterCollectionInstance*>::Failure(instanceBorrow.Error());
        if (!instance) {
            Log::Error(LogPlumeCook,
                       "Plume system {System}: the default instance of parameter collection "
                       "{Collection} could not be read ({Error})",
                       owner_, entry.asset, ErrorCodeName(instance.Error()));
            return Result<void>::Failure(instance.Error());
        }

        usize slot = 0;
        for (const PlumeStoredParameter& stored : instance.Value()->overrides) {
            auto layout = CookCollectionLayout(names, stored.type);
            if (!layout) {
                return Result<void>::Failure(layout.Error());
            }

            if (!CookCollectionHoldsObject(layout.Value())) {
                continue;
            }

            const ObjectHandle object = slot < instance.Value()->overrideObjects.Size()
                                            ? instance.Value()->overrideObjects[slot]
                                            : ObjectHandle{};
            ++slot;
            if (auto pushed = overrides.TryPushBack(CookCollectionOverride{stored.name, object});
                !pushed) {
                return pushed;
            }
        }
    }

    // 2) 컬렉션 매개변수마다 실제 객체(override가 앞선다).
    usize slot = 0;
    for (const PlumeStoredParameter& stored : collection.parameters) {
        auto layout = CookCollectionLayout(names, stored.type);
        if (!layout) {
            return Result<void>::Failure(layout.Error());
        }

        if (!CookCollectionHoldsObject(layout.Value())) {
            continue;
        }

        ObjectHandle object = slot < collection.parameterObjects.Size()
                                  ? collection.parameterObjects[slot]
                                  : ObjectHandle{};
        ++slot;
        for (const CookCollectionOverride& override : overrides) {
            if (override.name == stored.name) {
                object = override.object;
                break;
            }
        }

        auto nameText = names.Acquire(stored.name);
        if (!nameText) {
            return Result<void>::Failure(nameText.Error());
        }

        auto port = ports_.TryEmplaceBack(*allocator_);
        if (!port) {
            return Result<void>::Failure(port.Error());
        }

        port.Value()->object = object;
        if (auto copied = port.Value()->name.TryAppend(nameText.Value().View()); !copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

void PlumeCookCollectionResolver::LogOnce(StringView space, StringView reason) const noexcept {
    for (const String& earlier : logged_) {
        if (EqualsIgnoringAsciiCase(earlier.View(), space)) {
            return;
        }
    }

    // 기록을 못 남기면 다음 호출이 다시 알린다(알림이 빠지지는 않는다).
    String copy(*allocator_);
    if (copy.TryAppend(space)) {
        (void)logged_.TryPushBack(Move(copy));
    }

    Log::Error(LogPlumeCook, "Plume system {System} reads NPC.{Namespace}, {Reason}", owner_, space,
               reason);
}

Result<PlumeResolvedCollection>
PlumeCookCollectionResolver::ResolveCollection(StringView collectionNamespace) const noexcept {
    if (index_ == nullptr || ownerEntry_ == nullptr) {
        LogOnce(collectionNamespace, "but the cook index is unavailable");
        return Result<PlumeResolvedCollection>::Failure(ErrorCode::CorruptData);
    }

    for (const Opened& entry : opened_) {
        if (!EqualsIgnoringAsciiCase(entry.space.View(), collectionNamespace)) {
            continue;
        }

        if (entry.error == ErrorCode::None) {
            return Result<PlumeResolvedCollection>::Success(PlumeResolvedCollection{
                entry.asset, entry.collectionNamespace, entry.parameters.View()});
        }

        return Result<PlumeResolvedCollection>::Failure(
            entry.error == ErrorCode::NotFound || entry.error == ErrorCode::AlreadyExists
                ? entry.error
                : ErrorCode::CorruptData);
    }

    LogOnce(collectionNamespace,
            allMarked_ ? StringView("which its asset tags do not list; resave the reading assets")
                       : StringView("which its asset tags do not list; resave the assets saved "
                                    "before PU11a1"));
    return Result<PlumeResolvedCollection>::Failure(ErrorCode::CorruptData);
}

Result<void> PlumeCookCollectionResolver::CopyUse(PlumeCookCollectionUse& out) const noexcept {
    for (const Opened& entry : opened_) {
        if (entry.error != ErrorCode::None) {
            continue;
        }

        if (auto pushed =
                out.assets.TryPushBack(PlumeCookCollectionAsset{entry.asset, entry.collection});
            !pushed) {
            return pushed;
        }
    }

    for (const PlumeCookCollectionPort& port : ports_) {
        auto added = out.ports.TryEmplaceBack(out.ports.GetAllocator());
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        added.Value()->object = port.object;
        if (auto copied = added.Value()->name.TryAppend(port.name.View()); !copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
