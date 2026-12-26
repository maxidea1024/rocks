#pragma once

#include <Core/Containers/Array.h>
#include <NetReplication/NetSchema.h>
#include <Object/TypeLease.h>

namespace rocks::net {

// 등록된 클래스의 복제 필드를 NetSchema가 읽는 모양 나무로 옮긴다(Docs/Design/GameNetworking
// 6.16절). 나무는 lease가 사는 동안, 그리고 이 객체가 사는 동안 유효하다.
//
// 사용 예:
//   NetShapeTree tree(allocator);
//   if (auto built = tree.Build(lease, failure); !built) { return built; }
//   NetSchema::TryMake({lease.Id(), NetTypeName(lease), tree.Fields()}, &failure);
class NetShapeTree {
public:
    explicit NetShapeTree(Allocator& allocator) noexcept;

    // 오류: 자기 자신을 담는 struct나 bit 멤버는 Unsupported, 모양이 너무 많으면
    // CapacityExceeded, OutOfMemory. failure에 필드·멤버와 이유를 남긴다.
    Result<void> Build(const TypeLease& type, NetSchemaFailure& failure) noexcept;

    // 복제 번호 순서다.
    Span<const NetValueShape> Fields() const noexcept;

private:
    using Shapes = Array<NetValueShape>;

    // 필드나 멤버 하나에 등록부가 주는 것이다.
    struct Source {
        const FieldSchema& schema;
        const RuntimeContainerOps* container;
        RuntimeReferenceAssignFunction assignReference;
        const EnumSchema* enumeration;
        const EnumSchema* keyEnumeration;
        StructView structure;
    };

    Result<void> Fail(ErrorCode error, const char* reason) noexcept;
    Result<Shapes> MakeShapes(usize count) noexcept;
    Result<Span<const NetValueShape>> Keep(Shapes shapes) noexcept;
    Result<void> Fill(NetValueShape& shape, const Source& source) noexcept;
    Result<void> FillStruct(NetValueShape& shape, const StructView& structure) noexcept;

    Allocator* allocator_;
    NetSchemaFailure* failure_ = nullptr;
    // 배열마다 자기 블록을 가지므로 뒤에 더해도 앞에서 준 Span이 유효하다.
    Array<Shapes> storage_;
    Span<const NetValueShape> fields_{};
    usize total_ = 0;
};

} // namespace rocks::net
