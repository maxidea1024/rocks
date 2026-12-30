#pragma once

#include <Serialization/WireSlot.h>

// 지역화 문구 값(WireType::Text = 18)이다(설계: Docs/Design/ReflectionExtensions.ko.md 1.2·13절 —
// 리플렉션 rocks::Text의 영속 형태).
//
// 형식: u8 형태 + 형태별 내용. 0 = 비어 있음(내용 없음), 1 = Invariant(String 원문), 2 =
// Localized(Guid textId + U64 sourceRevision + String fallback 원문), 3 = CodeLiteral(String 키 +
// String 저장 당시 원문 — 코드 문구 참조, Docs/Design/Localization 4.9절. textId·revision은 키에서
// 파생하므로 저장하지 않는다. 키는 비어 있지 않고 TextWireMaxKeyBytes 이하다), 4 =
// Composed(U64 길이 + 이력 byte — Format·숫자·대소문자 조합 문구, Localization TextHistory.h의
// 형식이고 이 계층은 안을 보지 않는다. 비어 있지 않다). 그 밖의 형태 byte는 CorruptData다(읽기 —
// AssetSystem 19장). Localized의 textId·sourceRevision은 0이 아니다(Localization Text::Localized와
// 같은 규칙 — 읽은 0은 CorruptData, 쓰기 인자 0은 InvalidArgument). 필드 값 자리에서는 payload
// 전체가 값 하나이고, ValueArray 원소·Map 값 자리에서는 같은 byte를 길이 prefix 없이 이어 붙인다.
// 원문 byte 상한(Localization TextCreateLimits)은 codec이 보고, 이 계층은 Archive 값
// 한도(maxValueBytes)만 건다.
//
// 사용 예:
//   TextWireValue value;
//   value.form = TextWireForm::Localized;
//   value.textId = id;
//   value.sourceRevision = 3;
//   value.source = "Inventory";
//   if (auto written = WriteTextWire(out, value); !written) {
//       return written;
//   }
//
//   auto read = ReadTextWire(reader);   // read.Value().source는 reader 원본을 빌린다
namespace rocks {

// Text 영속 형태다(형태 byte 값).
enum class TextWireForm : uint8 {
    Empty = 0,
    Invariant = 1,
    Localized = 2,
    CodeLiteral = 3,
    Composed = 4
};

// CodeLiteral 키의 최대 byte 수다(Localization MaxTextKeyBytes와 같다 — 이 계층은 Localization에
// 기대지 않으므로 값을 따로 두고, 두 모듈을 함께 보는 ObjectRuntime codec이 같은지 확인한다). 키
// 문법은 Localization이 본다(Text::CodeLiteral).
inline constexpr usize TextWireMaxKeyBytes = 128;

// Localized 값 안 textId의 byte 위치다(형태 byte 다음 — 제자리 id 바꾸기가 쓴다,
// ObjectSerialization RewriteWireTextIds).
inline constexpr usize TextWireIdOffset = 1;

// Text 값 하나다. source·key·history는 빌린 값이다(쓰기는 호출 동안, 읽기는 reader 원본 수명 동안
// 유효하다).
struct TextWireValue {
    TextWireForm form = TextWireForm::Empty;
    // Invariant 원문, Localized fallback 원문, CodeLiteral 저장 당시 원문이다(Empty면 빈 값).
    StringView source{};
    // Localized만 쓴다(0이 아니다). 그 밖의 형태에서는 0이다.
    Guid textId{};
    uint64 sourceRevision = 0;
    // CodeLiteral만 쓴다(비어 있지 않다). 그 밖의 형태에서는 비어 있다.
    StringView key{};
    // Composed만 쓴다(비어 있지 않은 이력 byte). 그 밖의 형태에서는 비어 있다.
    Span<const uint8> history{};
};

// value를 쓴다. 형태가 다섯 밖이거나 형태에 맞지 않는 칸(Empty의 원문·textId·revision·key,
// Invariant의 textId·revision·key, Localized의 textId 0·revision 0·key, CodeLiteral의
// textId·revision, 빈 키·TextWireMaxKeyBytes를 넘는 키·잘못된 UTF-8 키, Composed의 원문·
// textId·revision·key와 빈 이력, 그 밖 형태의 이력)이 있으면 쓰기 전에 InvalidArgument다. 원문이
// 유효한 UTF-8이 아니면 InvalidArgument, 크기·예산 한도는 CapacityExceeded, 할당 실패는
// OutOfMemory다(out의 오류). 실패하면 out의 byte는 호출 전 그대로다(소비한 예산은 환급하지 않는다).
// ArchiveWriter의 Write*처럼 원문이 out 자신의 View를 가리켜도 된다(성장 뒤 위치를 보정한다).
// 예산은 operation 하나와 쓴 byte(원문 UTF-8 검사 포함)다.
ROCKS_SERIALIZATION_API Result<void> WriteTextWire(ArchiveWriter& out,
                                                   const TextWireValue& value) noexcept;

// 값 하나를 읽는다. 형태 byte가 다섯 밖이거나 내용이 잘렸거나 원문·키가 유효한 UTF-8이 아니거나
// Localized의 textId·sourceRevision이 0이거나 CodeLiteral 키가 비었거나 TextWireMaxKeyBytes를
// 넘거나 Composed 이력이 비면 CorruptData(잘림·UTF-8은 reader의 오류), 원문·이력 길이가
// maxValueBytes를 넘으면 CapacityExceeded다. 실패하면 cursor는 호출 전 위치다(소비한 예산은
// 환급하지 않는다). 예산은 읽은 Read*마다 operation 하나와 byte다.
ROCKS_SERIALIZATION_API Result<TextWireValue> ReadTextWire(ArchiveReader& in) noexcept;

} // namespace rocks
