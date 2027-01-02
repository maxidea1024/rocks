#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <MaterialSchema/MaterialCollectionEntry.h>
#include <MaterialSchema/MaterialCollectionValues.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {
struct ObjectAccessContext;
class ObjectRegistry;
} // namespace rocks

// 시험 머티리얼이 읽는 파라미터 컬렉션의 기본값이다(Docs/Design/MaterialSystem 9.9절). 월드
// 경로(MaterialRenderCache)처럼 쿠킹한 컬렉션을 펼쳐 머티리얼 추가에 싣는다.
namespace sandbox {

// 펼친 컬렉션 하나다.
struct TestParameterCollection {
    explicit TestParameterCollection(rocks::Allocator& allocator) noexcept
        : entries(allocator), values(allocator) {
    }

    rocks::AssetId asset;
    rocks::ContentHash layout;
    rocks::Array<rocks::material::MaterialCollectionEntry> entries;
    // layout 순서의 기본값이다.
    rocks::Array<rocks::Vec4> values;
};

// 사용 예:
//   if (!collections.Add(registry, access, materialIndex, tables.collections.View())) { ... }
//   ... // 모든 머티리얼을 더한 뒤
//   desc.parameterCollections = collections.DefaultsOf(materialIndex);
class TestParameterCollections {
public:
    explicit TestParameterCollections(rocks::Allocator& allocator) noexcept;

    // 머티리얼이 참조하는 컬렉션(ResolveMaterialReferenceTables의 collections)을 더한다. 처음 보는
    // 컬렉션만 펼친다. 머티리얼마다 한 번 부른다. 실패는 원인을 찍고 거짓이다. 에셋 Registry 접근
    // 범위 안에서 부른다.
    bool Add(rocks::ObjectRegistry& registry, const rocks::ObjectAccessContext& access,
             rocks::uint32 material, rocks::Span<const rocks::ObjectHandle> collections) noexcept;

    // 머티리얼의 기본값이다(참조 순서). 컬렉션이 없는 머티리얼이면 비어 있다. Add를 다시 부르면
    // 무효가 된다.
    rocks::Span<const rocks::material::MaterialCollectionValues>
    DefaultsOf(rocks::uint32 material) const noexcept;

    // 파라미터 id를 가진 컬렉션이다. 없으면 null이다.
    const TestParameterCollection* FindByParameter(const rocks::Guid& parameter) const noexcept;

private:
    // 머티리얼 하나가 defaults_에서 차지하는 범위다.
    struct Range {
        rocks::uint32 material = 0;
        rocks::usize begin = 0;
        rocks::usize count = 0;
    };

    bool FindOrFlatten(rocks::ObjectRegistry& registry, const rocks::ObjectAccessContext& access,
                       rocks::ObjectHandle object, rocks::usize& index) noexcept;

    rocks::Allocator& allocator_;
    rocks::Array<TestParameterCollection> collections_;
    rocks::Array<rocks::material::MaterialCollectionValues> defaults_;
    rocks::Array<Range> ranges_;
};

} // namespace sandbox
