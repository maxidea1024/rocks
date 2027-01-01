#include "PlumeSystemCollections.h"

#include "PlumeCompilerAllocator.h"

#include <Core/Move.h>
#include <Core/Text/Name.h>

namespace rocks::detail {

namespace {

constexpr StringView CollectionReadPrefix = "NPC.";

// name의 글을 out에 옮긴다. 오류: 이름 pool 조회 실패·OutOfMemory.
Result<void> CollectionCopyName(NamePool& names, Name name, String& out) noexcept {
    auto lease = names.Acquire(name);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    out.Clear();
    if (!out.TryAppend(lease.Value().View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

} // namespace

bool IsPlumeCollectionName(StringView text) noexcept {
    // 접두는 대소문자를 구분한다(12.11.5절 — 번역기의 외부 이름 규칙 MapConstantNamespaces와 같다).
    return text.StartsWith(CollectionReadPrefix, StringComparison::CaseSensitive);
}

Result<PlumeCollectionLookup> LookupPlumeCollection(const PlumeCollectionResolver* resolver,
                                                    const NamePool& names,
                                                    StringView text) noexcept {
    using Out = Result<PlumeCollectionLookup>;
    PlumeCollectionLookup found;
    const usize start = CollectionReadPrefix.ByteCount();
    usize dot = start;
    while (dot < text.ByteCount() && text.Data()[dot] != '.') {
        ++dot;
    }

    if (dot == start || dot >= text.ByteCount()) {
        found.status = PlumeCollectionLookupStatus::BadName;
        return Out::Success(found);
    }

    if (resolver == nullptr) {
        found.status = PlumeCollectionLookupStatus::Missing;
        return Out::Success(found);
    }

    auto resolved = resolver->ResolveCollection(text.SliceBytes(start, dot - start));
    if (!resolved) {
        switch (resolved.Error()) {
        case ErrorCode::OutOfMemory:
            return Out::Failure(ErrorCode::OutOfMemory);
        case ErrorCode::NotFound:
            found.status = PlumeCollectionLookupStatus::Missing;
            break;
        case ErrorCode::AlreadyExists:
            found.status = PlumeCollectionLookupStatus::Ambiguous;
            break;
        default:
            found.status = PlumeCollectionLookupStatus::Invalid;
            break;
        }

        return Out::Success(found);
    }

    found.collection = resolved.Value();
    found.status = PlumeCollectionLookupStatus::ParameterMissing;
    // 선언 이름은 요청 pool의 이름이다. 읽은 글이 pool에 없으면 같은 이름의 선언도 없다.
    auto name = names.TryFind(text);
    if (!name) {
        return Out::Success(found);
    }

    for (const PlumeUserParameterDecl& parameter : found.collection.parameters) {
        if (parameter.name == name.Value()) {
            found.status = PlumeCollectionLookupStatus::Found;
            found.parameter = &parameter;
            break;
        }
    }

    return Out::Success(found);
}

StringView PlumeCollectionProblemDetail(PlumeCollectionLookupStatus status) noexcept {
    switch (status) {
    case PlumeCollectionLookupStatus::BadName:
        return "the name has no collection namespace";
    case PlumeCollectionLookupStatus::Missing:
        return "no parameter collection has this namespace";
    case PlumeCollectionLookupStatus::Ambiguous:
        return "more than one parameter collection has this namespace";
    case PlumeCollectionLookupStatus::Invalid:
        return "the parameter collection is invalid";
    case PlumeCollectionLookupStatus::Found:
    case PlumeCollectionLookupStatus::ParameterMissing:
        break;
    }

    return StringView();
}

Result<int32> AddPlumeCollectionParameter(NamePool& names, const PlumeCollectionLookup& found,
                                          PlumeCompiledSystem& result) noexcept {
    using Out = Result<int32>;
    const PlumeUserParameterDecl& parameter = *found.parameter;
    int32 collection = -1;
    for (usize index = 0; index < result.collections.Size(); ++index) {
        if (result.collections[index].asset == found.collection.asset) {
            collection = static_cast<int32>(index);
            break;
        }
    }

    if (collection < 0) {
        PlumeCompiledCollectionData added(detail::PlumeCompilerAllocator());
        added.asset = found.collection.asset;
        if (auto copied = CollectionCopyName(names, found.collection.collectionNamespace,
                                             added.collectionNamespace);
            !copied) {
            return Out::Failure(copied.Error());
        }

        if (!result.collections.TryPushBack(Move(added))) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        collection = static_cast<int32>(result.collections.Size() - 1);
    }

    PlumeCompiledCollectionParameterData added(detail::PlumeCompilerAllocator());
    added.collection = collection;
    added.type = parameter.type;
    if (auto copied = CollectionCopyName(names, parameter.name, added.name); !copied) {
        return Out::Failure(copied.Error());
    }

    for (usize index = 0; index < result.collectionParameters.Size(); ++index) {
        const PlumeCompiledCollectionParameterData& earlier = result.collectionParameters[index];
        if (earlier.collection == collection &&
            NameTextEquals(earlier.name.View(), added.name.View())) {
            return Out::Success(static_cast<int32>(index));
        }
    }

    if (!result.collectionParameters.TryPushBack(Move(added))) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    return Out::Success(static_cast<int32>(result.collectionParameters.Size() - 1));
}

} // namespace rocks::detail
