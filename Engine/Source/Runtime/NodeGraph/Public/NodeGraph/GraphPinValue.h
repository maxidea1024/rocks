#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodeTypeDescriptor.h>
#include <Meta/TypeSchema.h>

// 입력 핀 값 편집의 중립 값과 schema 질의다(Docs/Design/NodeGraph 11.4.7절 NG5e2 GD-V51). 화면은
// GraphSchema의 DescribePinValue로 편집기 종류를 묻고, DecodePinValue로 저장 값(PinValueEntry.value
// Record)을 읽으며, 사용자가 바꾼 값을 BuildPinValueCommands로 명령(SetInputDefault·
// ResetInputDefault)으로 만든다. 값 struct Record는 도메인이 정한다(머티리얼 MaterialPinValue 등).
namespace rocks::nodegraph {

class GraphSchema;
class GraphCommandList;

// 핀 값 편집기 종류다(UE 핀 값 위젯 — SGraphPinNum·SGraphPinVector·SGraphPinColor 등 대응).
enum class GraphPinValueKind : uint8 {
    // 편집기 없음(schema 기본).
    None,
    Bool,
    Integer,
    Float,
    Vector2,
    Vector3,
    Vector4,
    Color,
    Enum,
    Text,
    // 에셋 하나를 고른다(UE SGraphPinObject). 값은 에셋 id다.
    Asset
};

// 중립 값의 최대 성분 수다(Vector4·Color).
inline constexpr uint32 MaxGraphPinValueComponents = 4;

// kind의 성분 수다(Float 1, Vector2 2, Vector3 3, Vector4·Color 4, 그 밖 0).
constexpr uint32 GraphPinValueComponentCount(GraphPinValueKind kind) noexcept {
    switch (kind) {
    case GraphPinValueKind::Float:
        return 1;
    case GraphPinValueKind::Vector2:
        return 2;
    case GraphPinValueKind::Vector3:
        return 3;
    case GraphPinValueKind::Vector4:
    case GraphPinValueKind::Color:
        return 4;
    default:
        return 0;
    }
}

// 화면과 도메인 사이 중립 값이다(UE는 문자열 DefaultValue). kind가 쓰는 칸만 뜻이 있다: Bool
// boolean, Integer integer, Float·Vector·Color components(Color는 선형 RGBA), Enum enumValue(도메인
// 안정 값 — 순서 아님), Text text, Asset asset(AssetId의 Guid 값
// — 0은 고르지 않음).
//
// 수명: text는 빌린 글이다. DecodePinValue가 채운 text는 그 Record byte를, 화면이 채운 text는
// 편집기 글을 가리킨다 — 다음 편집·통지 전까지만 쓴다.
struct GraphPinValue {
    GraphPinValueKind kind = GraphPinValueKind::None;
    bool boolean = false;
    int64 integer = 0;
    double components[MaxGraphPinValueComponents] = {0.0, 0.0, 0.0, 0.0};
    int64 enumValue = 0;
    StringView text;
    Guid asset;
};

// Enum 편집기 항목 하나다. name은 영어 정적 data(schema 등록 동안 산다)다.
struct GraphPinEnumEntry {
    int64 value = 0;
    StringView name;
};

// 핀 값 편집기 서술이다(DescribePinValue가 채운다). 가리키는 data(enumEntries·componentNames
// 문구)는 schema 정적 data다.
struct GraphPinValueInfo {
    GraphPinValueKind kind = GraphPinValueKind::None;
    // 저장 값이 없을 때 보이는 값이다. 이 값과 같은 값을 넣으면 저장 값을 지운다(GD3).
    GraphPinValue defaultValue;
    Span<const GraphPinEnumEntry> enumEntries;
    // Color 편집기가 알파를 보이고 고치게 하는가(UE SGraphPinColor bUseAlpha).
    bool useAlpha = true;
    // 성분 이름표다(영어). 비면 화면 기본 X·Y·Z·W다.
    Span<const StringView> componentNames;
    // Asset 칸이 고를 수 있는 대표 객체 타입이다(파생 포함). 0이면 모든 타입이다. 화면이 거르는 데
    // 쓰고, 이미 저장된 다른 타입의 값은 그대로 보인다.
    TypeId assetType{};
    // Integer·Float·Vector 칸 범위다(없으면 무제한).
    Optional<double> minValue;
    Optional<double> maxValue;
};

// 핀 값 질의다(질의 동안만 유효). descriptor는 지금 서술의 핀이고, 고아 핀이면 null이며 type은 고아
// 핀의 lastType이다(타입 기준 서술 — 같은 타입에는 같은 kind).
struct GraphPinValueQuery {
    const GraphReadView* view = nullptr;
    Guid graph;
    const GraphNode* node = nullptr;
    Name pin;
    const PinDescriptor* descriptor = nullptr;
    PinTypeId type = UnresolvedPinType;
    // Decode·Encode의 임시 할당이다. 둘을 부르려면 null이 아니어야 한다.
    Allocator* allocator = nullptr;
};

// 값을 받지 않은 사유다(EncodePinValue·BuildPinValueCommands가 채운다). nonFinite는 공용 검사(무한·
// NaN 성분)이고, 그 밖은 schema의 reasonCode다(문구는 GraphSchema::PinValueRejectMessage).
struct GraphPinValueReject {
    bool nonFinite = false;
    uint32 reasonCode = 0;
};

// 비유한 성분 거부의 영어 문구다(화면 tooltip·로그).
inline constexpr StringView GraphPinValueNonFiniteMessage = "The value must be a finite number";
// schema가 사유 문구를 주지 않은 거부의 영어 문구다.
inline constexpr StringView GraphPinValueRejectedMessage = "The graph schema rejected this value";

// node의 pin 입력 저장 값이다(없으면 null).
ROCKS_NODEGRAPH_API const PinValueEntry* FindInputDefault(const GraphNode& node, Name pin) noexcept;

// 사용자가 바꾼 값 value를 명령으로 만든다(11.4.7절 GD-V51). 순서: 성분이 유한한지 공용 검사 →
// schema.EncodePinValue(value) → 기본값(info.defaultValue)의 Encode와 byte가 같으면 저장 값이 있을
// 때 ResetInputDefault, 저장 값을 다시 Encode한 것(Encode(Decode(저장)))과 같으면 명령 없음, 그
// 밖은 SetInputDefault(Encode 결과)다. 저장 값 Decode가 실패하면 다르다고 본다. out에 덧붙인 명령이
// 없으면 바꿀 것이 없다.
//
// 사용 예:
//   GraphPinValueReject reject;
//   auto built = BuildPinValueCommands(schema, query, info, edited, commands, reject);
//   if (!built && built.Error() == ErrorCode::InvalidArgument) { // reject로 사유 문구 }
//
// 오류: 비유한 성분·schema 거부는 InvalidArgument(reject를 채운다),
// query.descriptor·node·allocator가 null(고아 핀은 읽기 전용)이거나 value.kind가 info.kind와 다르면
// InvalidArgument(reject는 비어 있다), 기본값 Encode 실패는 그 오류, 할당 실패.
ROCKS_NODEGRAPH_API Result<void>
BuildPinValueCommands(const GraphSchema& schema, const GraphPinValueQuery& query,
                      const GraphPinValueInfo& info, const GraphPinValue& value,
                      GraphCommandList& out, GraphPinValueReject& reject) noexcept;

} // namespace rocks::nodegraph
