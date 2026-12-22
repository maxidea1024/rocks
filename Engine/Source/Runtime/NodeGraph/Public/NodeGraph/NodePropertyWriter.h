#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>

// 값 struct Record 쓰기다(Docs/Design/NodeGraph 11.4.7절 NG5e2 — NodePropertyReader의 짝). 화면이
// 핀 값을 저장할 때 객체 Registry 없이 schema 필드 이름으로 Record byte를 만든다(NodeGraph는
// TypeLease를 쥐지 않는다 — nodegraph-boundary). wire는 리플렉션 codec과 같은 규칙(정수 폭 한도
// 포함)이다. 단일 값 필드(Bool·정수·Float32·Float64·Guid·String·Name)와 struct 배열 필드만 받는다 —
// enum 필드는 선언 값 검사에 TypeRegistry가 필요해 받지 않는다(도메인은 정수 필드에 안정 값을
// 담는다). 필드는 schema
// 순서로 담는다(부른 순서와 무관하게 같은 값은 같은 byte). 모든 필드를 쓴 Record는
// SaveStructRecord와 byte가 같다. 쓰지 않은 필드는 읽을 때 기본값이다(누락 = 기준).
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
    Result<void> WriteGuid(StringView field, Guid value) noexcept;
    // String·Name 필드의 원문이다(Name은 표시 문자열 — 빈 문자열이 None).
    Result<void> WriteText(StringView field, StringView value) noexcept;
    // struct 배열 필드다. elements는 원소마다의 Record byte다(원소 schema로 만든 writer의 Finish
    // 결과). 추가 오류: 원소가 struct가 아니거나 element가 필드의 원소 타입이 아니면 TypeMismatch,
    // 원소의 Record가 element의 것이 아니면 InvalidArgument, 배열 한도 CapacityExceeded.
    //
    // 사용 예(layer 하나):
    //   NodePropertyWriter layer(allocator, GeneratedType<Layer>::Schema());
    //   layer.WriteText("name", "Grass");
    //   auto bytes = layer.Finish();
    //   const Span<const uint8> elements[] = {bytes.Value().View()};
    //   writer.WriteStructArray("layers", GeneratedType<Layer>::Schema(), elements);
    Result<void> WriteStructArray(StringView field, const TypeSchema& element,
                                  Span<const Span<const uint8>> elements) noexcept;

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
    Result<void> Store(usize index, uint32 wire, Span<const uint8> payload) noexcept;

    Allocator* allocator_;
    const TypeSchema* schema_;
    Array<Field> fields_;
    Array<uint8> bytes_;
};

} // namespace rocks::nodegraph
