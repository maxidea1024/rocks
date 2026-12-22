#pragma once

#include <AssetRuntime/PackageReader.h>
#include <AssetRuntime/PackageTags.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/TypeSchema.h>

namespace rocks {

// 파생 에셋의 색인 항목 내용이다(Docs/Design/AssetSystem 23.3절). 생성기의 Describe가 비어 있는
// 값을 채운다. 순서는 상관없다. 색인에 넣는 쪽이 정렬하고 중복을 없앤다.
struct DerivedAssetDescription {
    explicit DerivedAssetDescription(Allocator& allocator) noexcept
        : exportTypes(allocator), dependencies(allocator), tags(allocator) {
    }

    // 대표 에셋의 타입이다.
    TypeId type{};
    // 패키지에 들 객체의 타입 가운데 type이 아닌 것이다(보통 비어 있다).
    Array<TypeId> exportTypes;
    // Hard와 Build 의존이다. 만든 패키지가 실제로 갖는 의존을 모두 담아야 한다(더 있어도 된다).
    Array<PackageDependencyEntry> dependencies;
    // 그 타입의 저장 hook이 냈을 태그다.
    Array<PackageTag> tags;
};

} // namespace rocks
