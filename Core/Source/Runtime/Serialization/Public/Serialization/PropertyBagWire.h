#pragma once

#include <Core/Containers/Array.h>
#include <Serialization/WireSlot.h>

// 매개변수 묶음 값(WireType::PropertyBag = 19)이다(설계: Docs/Design/ReflectionExtensions.ko.md
// 28.2절 — 리플렉션 B9n, StateTree 2.6절). 서술의 뜻(종류 번호 범위·이름 규칙·TypeId)은 읽는 쪽
// (ObjectRuntime codec)이 보고, 여기서는 형식만 다룬다.
//
// 형식(필드 값 자리 — payload 전체): u8 형식 버전, u32 서술 수, 서술마다 {Guid id, String 이름,
// u8 값 종류, Guid 값 type id, u8 컨테이너, u8 키 종류, Guid 키 type id}, 그다음 서술 수가 0이
// 아니면 Record 하나(schema = 묶음 배치 TypeId). 서술 수 0이면 Record가 없다(빈 묶음). ValueArray
// 원소·Map 값 자리에서는 u64 길이와 같은 내용이다.
//
// 사용 예(읽기 — 필드 값):
//   Array<PropertyBagWireDesc> descs(scratch);
//   auto bag = ReadPropertyBagField(value, MaxPropertyBagProperties, &descs);
//   if (!bag) {
//       return Result<void>::Failure(bag.Error());
//   }
//
// 사용 예(쓰기 — 원소 자리):
//   auto writer = PropertyBagWireWriter::Begin(out, true, 1, count);
//   for (...) { writer.Value().AddDesc(desc); }
//   // 서술 수가 0이 아니면 RecordWriter::Begin(out, layoutId, 1)로 Record 하나를 쓴다
//   writer.Value().End();
namespace rocks {

// 묶음 서술 하나의 wire 칸이다(name은 원본 byte를 빌린다).
struct PropertyBagWireDesc {
    Guid id{};
    StringView name;
    uint8 valueType = 0;
    Guid valueTypeId{};
    uint8 container = 0;
    uint8 keyType = 0;
    Guid keyTypeId{};
};

// 묶음 값 하나의 형식 칸이다(원본을 빌린다).
struct PropertyBagWire {
    // 형식 버전 byte다(값의 뜻은 읽는 쪽이 본다).
    uint8 version = 0;
    // 서술 수다(0이면 빈 묶음 — record가 빈 범위다).
    uint32 descCount = 0;
    // 값 Record 전체 byte와 그 header의 schema·schema version이다.
    Span<const uint8> record{};
    Guid schema{};
    uint32 schemaVersion = 0;

    bool IsEmpty() const noexcept {
        return descCount == 0;
    }
};

// 필드 값 자리: payload의 남은 byte 전부를 묶음 하나로 읽고 서술을 descs(있으면) 끝에 더한다
// (성공하면 payload는 끝에 놓인다 — descs가 null이면 서술 형식만 검사한다). 실패: 버전·서술 수·서술
// 칸이 잘렸거나 서술 수에 비해 byte가 모자라면 CorruptData, 서술 수가 maxDescs를 넘으면
// CapacityExceeded, 서술 수 0인데 byte가 남으면 CorruptData, 서술 뒤 내용이 Record 하나가 아니면
// ReadRecordHeader의 오류, 할당 실패 OutOfMemory. 실패하면 cursor는 호출 전 위치이고 descs는 부르기
// 전 길이다.
ROCKS_SERIALIZATION_API Result<PropertyBagWire>
ReadPropertyBagField(ArchiveReader& payload, uint32 maxDescs,
                     Array<PropertyBagWireDesc>* descs) noexcept;

// 원소·Map 값 자리: u64 길이 + 내용 하나를 읽는다. 길이 prefix가 잘렸거나 길이가 남은 byte보다
// 크면 CorruptData, maxValueBytes를 넘으면 CapacityExceeded이고, 내용 규칙은 ReadPropertyBagField와
// 같다(내용이 길이 안에서 끝나지 않으면 CorruptData). 실패 규칙도 같다.
ROCKS_SERIALIZATION_API Result<PropertyBagWire>
ReadPropertyBagElement(ArchiveReader& elements, uint32 maxDescs,
                       Array<PropertyBagWireDesc>* descs) noexcept;

// 묶음 값 하나를 쓴다: Begin(버전·서술 수, prefixed면 u64 길이 자리) → AddDesc × 서술 수 → 서술
// 수가 0이 아니면 호출자가 out에 Record 하나를 쓴다 → End(서술 수·Record 검사, 길이 채우기). 사이에
// out에 다른 것을 쓰면 End가 InvalidArgument다. 실패한 writer를 계속 쓰지 않는다(out의 내용은
// 정해지지 않는다 — 호출자가 버린다).
class ROCKS_SERIALIZATION_API PropertyBagWireWriter {
public:
    // prefixed는 원소·Map 값 자리(u64 길이 + 내용)인지다. out의 쓰기 오류를 그대로 돌려준다.
    static Result<PropertyBagWireWriter> Begin(ArchiveWriter& out, bool prefixed, uint8 version,
                                               uint32 descCount) noexcept;

    // 서술 하나를 쓴다. Begin에 준 수보다 많으면 InvalidArgument, 이름이 UTF-8이 아니면 out의
    // 오류(InvalidArgument)다.
    Result<void> AddDesc(const PropertyBagWireDesc& desc) noexcept;

    // 끝낸다: 쓴 서술 수가 Begin의 수와 다르면 InvalidArgument, 서술 수가 0이 아닌데 서술 뒤 byte가
    // Record 하나가 아니거나 0인데 byte가 있으면 InvalidArgument, prefixed면 길이를 채운다.
    Result<void> End() noexcept;

private:
    PropertyBagWireWriter(ArchiveWriter& out, usize start, bool prefixed, uint32 descCount) noexcept
        : out_(&out), start_(start), prefixed_(prefixed), descCount_(descCount) {
    }

    ArchiveWriter* out_;
    usize start_;
    usize descsEnd_ = 0;
    bool prefixed_;
    bool ended_ = false;
    uint32 descCount_;
    uint32 written_ = 0;
};

} // namespace rocks
