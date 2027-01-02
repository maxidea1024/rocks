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

    // type의 RPC 하나의 매개변수를 선언 순서의 필드로 옮긴다(8.13절). 필드의 ID는 자리다. 값의
    // 주소는 호출 frame의 칸이거나 보낸 쪽 인자의 주소다. 오류는 Build와 같고, 매개변수의 struct나
    // enum이 등록되지 않았으면 InvalidArgument, 원소 단위 컨테이너면 Unsupported다.
    Result<void> BuildArguments(const TypeLease& type, uint32 rpc,
                                NetSchemaFailure& failure) noexcept;

    // 입력 struct(TypeFlags::NetInput)를 멤버로 나뉘는 필드 하나로 옮긴다(9.19절). 그래서 값의
    // 주소는 struct의 주소다. 오류는 Build와 같다.
    Result<void> BuildInput(const TypeLease& type, NetSchemaFailure& failure) noexcept;

    // 복제 번호나 매개변수의 순서다.
    Span<const NetValueShape> Fields() const noexcept;

    // BuildArguments가 연 struct와 enum이다. 모양이 이것들을 가리키므로 NetSchema가 사는 동안
    // 쥐어야 한다.
    Array<TypeLease> TakeTypes() noexcept;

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
    Result<void> FillArgument(NetValueShape& shape, const TypeLease& type,
                              const ParameterSchema& parameter,
                              const RuntimeParameterOps& ops) noexcept;
    // enum이나 struct면 열어 types_에 두고 돌려준다. 아니면 null이다.
    Result<const TypeLease*> OpenValueType(const TypeLease& type, const ValueType& value) noexcept;
    Result<void> FillStruct(NetValueShape& shape, const StructView& structure) noexcept;

    Allocator* allocator_;
    NetSchemaFailure* failure_ = nullptr;
    // 배열마다 자기 블록을 가지므로 뒤에 더해도 앞에서 준 Span이 유효하다.
    Array<Shapes> storage_;
    // 매개변수마다 많아야 둘이다. 자리를 미리 잡으므로 더해도 옮겨지지 않는다.
    Array<TypeLease> types_;
    Span<const NetValueShape> fields_{};
    usize total_ = 0;
};

} // namespace rocks::net
