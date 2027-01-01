#pragma once

#include <Core/Containers/Span.h>
#include <PolyteData/PolyteAttachmentTransform.h>

// 조립 메시의 붙임 표다(Docs/Design/Polyte 11.4.1절). 붙임마다 float4 넷이 먼저 이어지고, 그 뒤에
// 본의 영향이 float4마다 둘씩 온다. 렌더러는 이 word를 그대로 GPU에 올린다.
namespace rocks {

inline constexpr uint32 PolyteAttachmentRows = 4;
inline constexpr uint32 PolyteAttachmentRowWords = 4;
inline constexpr uint32 PolyteAttachmentWords = PolyteAttachmentRows * PolyteAttachmentRowWords;
inline constexpr uint32 PolyteInfluencesPerRow = 2;

// 붙임 수의 상한이다. 그리는 목록이 붙임 번호 + 1을 16 bit에 적는다.
inline constexpr uint32 PolyteMaxAttachments = 65535;

// 붙임 하나가 따라가는 본이다. 가중치는 0보다 크고 한 붙임의 합은 1이다.
struct PolyteAttachmentInfluence {
    uint32 bone = 0;
    float weight = 0.0f;
};

struct PolyteAttachmentRecord {
    // 부품 공간을 메시 공간으로 옮긴다.
    PolyteAttachmentTransform transform;
    // 변환이 길이를 늘리는 배수의 상한이다(PolyteAttachmentStretch).
    float stretch = 1.0f;
    // 거울처럼 뒤집는 변환이다.
    bool mirrored = false;
    // 부품(PolyteSubtreeRecord)의 번호다.
    uint32 part = 0;
    // 영향이 시작하는 float4다. 표의 처음부터 센다. 본이 움직이지 않는 메시면 둘 다 0이다.
    uint32 firstInfluenceRow = 0;
    uint32 influenceCount = 0;
};

// 붙임 하나를 PolyteAttachmentWords개의 word로 적고 읽는다. 정수는 float 값으로 적는다: bit로
// 채우면 장치가 NaN이나 아주 작은 수로 보고 바꿀 수 있다.
ROCKS_POLYTEDATA_API void WritePolyteAttachment(const PolyteAttachmentRecord& record,
                                                Span<uint32> words) noexcept;
ROCKS_POLYTEDATA_API PolyteAttachmentRecord ReadPolyteAttachment(Span<const uint32> words) noexcept;

// 영향 index번째를 읽는다. table은 표 전체다.
ROCKS_POLYTEDATA_API PolyteAttachmentInfluence ReadPolyteAttachmentInfluence(
    Span<const uint32> table, const PolyteAttachmentRecord& record, uint32 index) noexcept;

// 표가 맞는지 본다: 변환(IsPolyteAttachmentValid), 변환에서 다시 구한 늘어남과 뒤집힘, 부품 번호,
// 영향의 구간과 본 번호와 가중치. attachments는 붙임 수이고 parts는 부품 수, bones는 메시의 본
// 수(0이면 영향이 없어야 한다)다. table의 크기는 float4의 배수여야 한다.
ROCKS_POLYTEDATA_API bool IsPolyteAttachmentTableValid(Span<const uint32> table, uint32 attachments,
                                                       uint32 parts, uint32 bones) noexcept;

} // namespace rocks
