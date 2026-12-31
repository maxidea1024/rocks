#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/ScriptClassTags.h>
#include <AssetRuntime/PackageFormat.h>
#include <Core/Algorithms.h>
#include <Core/Optional.h>

namespace rocks {

Result<void> CookProcessor::Cook(CookContext& context) const noexcept {
    return WriteCookedPackage(context, 0);
}

namespace {

// 출력이 없는 배치를 바꾸는 bulk 원본이다(AssetSystem 20.5 2·21.1 6 — 선택 출력이 없으면 Optional
// → Sidecar, sidecar 출력이 없으면 Sidecar → Package).
class PlacementFallback final : public PackageBulkSource {
public:
    PlacementFallback(PackageBulkSource& next, bool sidecar, bool optional) noexcept
        : next_(next), sidecar_(sidecar), optional_(optional) {
    }

    Result<Span<const uint8>> ReadBulk(const BulkDataRef& ref) noexcept override {
        return next_.ReadBulk(ref);
    }

    Result<Span<const uint8>> ReadTransientBulk(const BulkDataRef& ref,
                                                Array<uint8>& scratch) noexcept override {
        return next_.ReadTransientBulk(ref, scratch);
    }

    Result<PackageStoredBulk> ReadStoredBulk(const BulkDataRef& ref) noexcept override {
        return next_.ReadStoredBulk(ref);
    }

    PackageBulkPlacement Placement(const BulkDataRef& ref) const noexcept override {
        PackageBulkPlacement placement = next_.Placement(ref);
        if (placement == PackageBulkPlacement::Optional && !optional_) {
            placement = PackageBulkPlacement::Sidecar;
        }

        if (placement == PackageBulkPlacement::Sidecar && !sidecar_) {
            placement = PackageBulkPlacement::Package;
        }

        return placement;
    }

private:
    PackageBulkSource& next_;
    bool sidecar_;
    bool optional_;
};

} // namespace

Result<void> CookProcessor::WriteCookedPackage(CookContext& context,
                                               uint32 minimumBulkAlignment) noexcept {
    const TargetProfile& profile = *context.profile;
    PackageWriteOptions options;
    options.kind = PackageKind::Cooked;
    options.profileId = profile.id.View();
    options.profileSettings = context.profileSettings;
    options.cookerVersion = context.cookerVersion;
    options.bulkCodec =
        profile.bulkCodec == CookBulkCodec::Zstd ? BulkCodec::Zstd : BulkCodec::None;
    const uint32 profileAlignment =
        profile.bulkAlignment == 0 ? PackageDefaultCookedBulkAlignment : profile.bulkAlignment;
    options.bulkAlignment =
        profileAlignment < minimumBulkAlignment ? minimumBulkAlignment : profileAlignment;
    options.bulkSource = context.bulkSource;
    options.softReferenceCheck = context.softReferenceCheck;
    options.excludedObjects = context.excludedObjects;
    options.residentDependencies = context.residentDependencies;
    options.sidecar = context.sidecar;
    options.optionalSidecar = context.optionalSidecar;
    Optional<PlacementFallback> fallback;
    if ((context.sidecar == nullptr || context.optionalSidecar == nullptr) &&
        context.bulkSource != nullptr) {
        fallback.Emplace(*context.bulkSource, context.sidecar != nullptr,
                         context.optionalSidecar != nullptr);
        options.bulkSource = &fallback.Value();
    }

    context.excludedReferences = 0;
    auto written = WritePackage(*context.allocator, *context.registry, context.access,
                                context.package, options, *context.sink, context.failure);
    if (!written) {
        return Result<void>::Failure(written.Error());
    }

    context.excludedReferences = written.Value().excludedReferences;
    return Result<void>::Success();
}

CookProcessorTable::CookProcessorTable(Allocator& allocator, TypeRegistry& types,
                                       const CookProcessor& fallback) noexcept
    : types_(&types), fallback_(&fallback), entries_(allocator), derivedGenerators_(allocator),
      derivedFilters_(allocator) {
}

Result<void> CookProcessorTable::AddDerivedGenerator(const DerivedAssetGenerator& generator,
                                                     DerivedCookFilter isCooked) noexcept {
    if (isCooked != nullptr) {
        if (auto reserved = derivedFilters_.TryReserve(derivedFilters_.Size() + 1); !reserved) {
            return reserved;
        }
    }

    if (auto added = derivedGenerators_.Add(generator); !added) {
        return added;
    }

    return isCooked != nullptr ? derivedFilters_.TryPushBack(DerivedFilter{&generator, isCooked})
                               : Result<void>::Success();
}

bool CookProcessorTable::CooksDerived(StringView generator,
                                      const TargetProfile& profile) const noexcept {
    for (const DerivedFilter& filter : derivedFilters_) {
        if (filter.generator->Name() == generator) {
            return filter.isCooked(profile);
        }
    }

    return true;
}

Result<void> CookProcessorTable::Register(TypeId type, const CookProcessor& processor) noexcept {
    if (type == TypeId{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const Entry& entry : entries_) {
        if (entry.type == type) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return entries_.TryPushBack(Entry{type, &processor});
}

Result<void> CookProcessorTable::AppendScriptClassAssets(const AssetIndexEntry& entry,
                                                         Array<AssetId>& out) const noexcept {
    if (scriptClasses_ == nullptr) {
        return Result<void>::Success();
    }

    Array<TypeId> classes(out.GetAllocator());
    if (auto listed = AppendTypeTags(entry, ScriptClassTagKey, classes); !listed) {
        return Result<void>::Failure(listed.Error());
    }

    for (const TypeId& type : classes) {
        if (auto appended = scriptClasses_->AppendClassAssets(type, out); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

Result<bool> CookProcessorTable::WriteScriptClassKey(NuggetKeyWriter& writer,
                                                     const AssetIndexEntry& entry) const noexcept {
    Allocator& allocator = entries_.GetAllocator();
    Array<TypeId> classes(allocator);
    auto invalid = AppendTypeTags(entry, ScriptClassTagKey, classes);
    if (!invalid) {
        return Result<bool>::Failure(invalid.Error());
    }

    if (classes.IsEmpty() && invalid.Value() == 0) {
        return Result<bool>::Success(false);
    }

    // 색인의 태그는 (키, 값) 순이고 같은 쌍이 없지만, 키가 그 순서에 기대지 않게 Guid 순으로 쓴다.
    algo::Sort(classes.View(), [](const TypeId& left, const TypeId& right) noexcept {
        return GuidLess(left, right);
    });
    writer.WriteU32(invalid.Value());
    if (auto written = WriteScriptClassKeys(writer, scriptClasses_, classes.View(), allocator);
        !written) {
        return Result<bool>::Failure(written.Error());
    }

    return Result<bool>::Success(true);
}

Result<const CookProcessor*> CookProcessorTable::Find(TypeId type) const noexcept {
    using Out = const CookProcessor*;
    if (type == TypeId{}) {
        return Result<Out>::Failure(ErrorCode::InvalidArgument);
    }

    // AssetTypeHookTable::Find와 같은 규칙이다(가장 가까운 base부터).
    TypeId current = type;
    while (current != TypeId{}) {
        for (const Entry& entry : entries_) {
            if (entry.type == current) {
                return Result<Out>::Success(entry.processor);
            }
        }

        auto lease = types_->Acquire(current);
        if (!lease) {
            return Result<Out>::Failure(lease.Error());
        }

        current = lease.Value().Schema().baseType;
    }

    return Result<Out>::Success(fallback_);
}

Result<void> CookProcessorTable::AppendAlwaysPrimaryTypes(const TargetProfile& profile,
                                                          Array<TypeId>& out) const noexcept {
    for (const Entry& entry : entries_) {
        if (!entry.processor->AlwaysPrimary(profile)) {
            continue;
        }

        if (auto added = out.TryPushBack(entry.type); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
