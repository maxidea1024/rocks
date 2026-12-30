#pragma once

#include <Base/Guid.h>
#include <Base/TypeTraits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>

// 값 struct Record 쓰기다(Docs/Design/NodeGraph 11.4.7절 NG5e2 — NodePropertyReader의 짝). 화면이
// 핀 값을 저장할 때 객체 Registry 없이 schema 필드 이름으로 Record byte를 만든다(NodeGraph는
// TypeLease를 쥐지 않는다 — nodegraph-boundary). wire는 리플렉션 codec과 같은 규칙(정수 폭 한도
// 포함)이다. 단일 값 필드(Bool·정수·Float32·Float64·Guid·에셋 id·String·Name·enum), 값 struct 필드,
// 배열 필드(문자열, Guid, 값 struct)를 받는다. 필드는 schema 순서로 담는다(부른 순서와 무관하게
// 같은 값은 같은 byte). 모든 필드를 쓴 Record는 SaveStructRecord와 byte가 같다. 쓰지 않은 필드는
// 읽을 때 기본값이다(누락 = 기준).
//
// 사용 예(머티리얼 핀 값):
//   NodePropertyWriter writer(allocator, GeneratedType<MaterialPinValue>::Schema());
//   writer.WriteFloat("x", 0.5f);
//   writer.WriteInteger("componentCount", 1);
//   auto bytes = writer.Finish();   // PinValueEntry.value.bytes에 담는다
//
// 수명: schema와 allocator는 writer보다 오래 산다. 결과 Array는 allocator보다 먼저 끝난다.
// 스레드: 한 writer를 여러 스레드가 함께 쓰지 않는다.
namespace rocks::nodegraph {

class NodePropertyReader;

class ROCKS_NODEGRAPH_API NodePropertyWriter {
public:
    NodePropertyWriter(Allocator& allocator, const TypeSchema& schema) noexcept;

    NodePropertyWriter(NodePropertyWriter&&) noexcept = default;
    NodePropertyWriter& operator=(NodePropertyWriter&&) noexcept = default;
    NodePropertyWriter(const NodePropertyWriter&) = delete;
    NodePropertyWriter& operator=(const NodePropertyWriter&) = delete;

    // 각 쓰기의 공통 오류: schema에 그 이름의 필드가 없으면 NotFound, 필드 종류가 맞지 않으면
    // TypeMismatch, 같은 필드를 두 번 쓰면 AlreadyExists, 할당 실패. 실패한 쓰기는 담긴 필드를
    // 바꾸지 않는다.
    Result<void> WriteBool(StringView field, bool value) noexcept;
    // 부호 있는·없는 정수 필드다. 필드 폭 밖이면 Overflow(부호 없는 필드에 음수 포함)다.
    Result<void> WriteInteger(StringView field, int64 value) noexcept;
    // Float32 필드다(Float64 필드에는 WriteDouble).
    Result<void> WriteFloat(StringView field, float value) noexcept;
    // Float64 필드다.
    Result<void> WriteDouble(StringView field, double value) noexcept;
    // Guid 필드나 에셋 id 필드다.
    Result<void> WriteGuid(StringView field, Guid value) noexcept;
    // String·Name 필드의 원문이다(Name은 표시 문자열 — 빈 문자열이 None).
    Result<void> WriteText(StringView field, StringView value) noexcept;
    // enum 필드다. 필드의 enum 타입이 T가 아니면 TypeMismatch다. C++ enum으로 받으므로 선언에 없는
    // 값을 따로 검사하지 않는다.
    //
    // 사용 예:
    //   writer.WriteEnum("transformType", PositionTransformSpace::World);
    template <typename T>
    Result<void> WriteEnum(StringView field, T value) noexcept {
        static_assert(IsEnumV<T>, "WriteEnum takes an enum value");
        return WriteEnumValue(field, GeneratedType<T>::Id(), static_cast<int64>(value));
    }

    // String·Name 배열 필드의 원소 원문이다(차례 그대로). 필드의 원소 수 상한을 넘으면
    // CapacityExceeded다.
    Result<void> WriteTextArray(StringView field, Span<const StringView> values) noexcept;
    // Guid·에셋 id 배열 필드다. 차례와 원소 수 상한은 WriteTextArray와 같다.
    Result<void> WriteGuidArray(StringView field, Span<const Guid> values) noexcept;
    // double 배열 필드다. 차례와 원소 수 상한은 WriteTextArray와 같다.
    Result<void> WriteDoubleArray(StringView field, Span<const double> values) noexcept;
    // 값 struct 배열 필드다. items는 원소마다 만든 Record(NodePropertyWriter::Finish 결과)이고
    // element는 그 schema다. 필드의 원소 타입이 element가 아니면 TypeMismatch, 원소가 element의
    // 지금 판 Record가 아니면 InvalidArgument, 원소 수가 필드 상한을 넘으면 CapacityExceeded다.
    //
    // 사용 예(이름 없는 입력 하나):
    //   NodePropertyWriter input(allocator, GeneratedType<CustomInput>::Schema());
    //   auto bytes = input.Finish();
    //   writer.WriteRecordArray("inputs", GeneratedType<CustomInput>::Schema(),
    //                           Span<const Array<uint8>>(&bytes.Value(), 1));
    Result<void> WriteRecordArray(StringView field, const TypeSchema& element,
                                  Span<const Array<uint8>> items) noexcept;
    // 값 struct 필드다. record는 element schema의 지금 판 Record다(NodePropertyWriter::Finish
    // 결과). 필드 타입이 element가 아니면 TypeMismatch, record가 그 Record가 아니면
    // InvalidArgument다.
    //
    // 사용 예(에셋 참조):
    //   NodePropertyWriter reference(allocator, GeneratedType<MaterialAssetReference>::Schema());
    //   reference.WriteGuid("assetId", asset.value);
    //   auto bytes = reference.Finish();
    //   writer.WriteRecord("texture", GeneratedType<MaterialAssetReference>::Schema(),
    //                      bytes.Value().View());
    Result<void> WriteRecord(StringView field, const TypeSchema& element,
                             Span<const uint8> record) noexcept;
    // source에 기록된 같은 필드의 값을 그대로 옮긴다. 기록되지 않았으면(기본값) 아무것도 쓰지
    // 않는다. 오류: source의 schema가 다르면 TypeMismatch, 저장된 판이 지금 판이 아니면
    // Unsupported.
    Result<void> CopyField(StringView field, NodePropertyReader& source) noexcept;
    // except에 없는 모든 필드를 CopyField로 옮긴다. 필드 몇 개만 바꾼 Record를 만들 때 쓴다.
    // except의 필드는 앞에서 이미 썼어도, 뒤에서 써도 된다. 오류: except에 schema에 없는 이름이
    // 있으면 NotFound, 그 밖은 CopyField와 같다. 실패하면 앞의 필드들은 이미 담겨 있다.
    //
    // 사용 예:
    //   const StringView changed[] = {"samplerType"};
    //   writer.CopyFieldsExcept(old, changed);
    //   writer.WriteEnum("samplerType", SamplerType::Normal);
    Result<void> CopyFieldsExcept(NodePropertyReader& source,
                                  Span<const StringView> except) noexcept;
    // 종류가 다른 노드의 Record source에서 이름과 형이 같은 필드를 그대로 옮긴다(노드 종류를 바꿀
    // 때). 이미 쓴 필드, except의 필드, source에 기록되지 않은 필드는 건너뛴다. except에는 이
    // schema에 없는 이름이 있어도 된다. 오류: 저장된 판이 source schema의 지금 판이 아니면
    // Unsupported, Record 오류, 할당 실패.
    //
    // 사용 예(Constant4를 Vector Parameter로):
    //   const StringView own[] = {"parameterId"};
    //   writer.CopyMatchingFields(oldNode, own);
    Result<void> CopyMatchingFields(NodePropertyReader& source,
                                    Span<const StringView> except) noexcept;

    // 담은 필드로 Record byte를 만든다(header schema = schema.id, version = schema.version). 필드를
    // 하나도 쓰지 않았어도 빈 Record를 만든다. writer는 그대로 남는다(다시 부르면 같은 byte).
    // 오류: Record 한도 CapacityExceeded, 할당 실패.
    Result<Array<uint8>> Finish() const noexcept;

private:
    // 담은 필드 하나다(payload는 bytes_의 [offset, offset + size)).
    struct Field {
        usize index = 0;
        uint32 wire = 0;
        usize offset = 0;
        usize size = 0;
    };

    // field 이름의 schema 색인을 찾고 이미 썼는지 본다.
    Result<usize> Prepare(StringView field) const noexcept;
    Result<void> WriteEnumValue(StringView field, TypeId type, int64 value) noexcept;
    Result<void> Store(usize index, uint32 wire, Span<const uint8> payload) noexcept;

    Allocator* allocator_;
    const TypeSchema* schema_;
    Array<Field> fields_;
    Array<uint8> bytes_;
};

} // namespace rocks::nodegraph
