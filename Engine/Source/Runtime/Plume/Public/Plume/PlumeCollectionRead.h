#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

class PlumeCollectionStore;
struct PlumeCompiledSystemData;

// 컬렉션 매개변수 값의 byte 꼴이다.
// - Plain: 타입 layout byte다(User 저장소 값과 같은 성분 규칙).
// - Position: World cm double 3개다. 채우기가 인스턴스 tile 원점을 빼 float 셋으로 쓴다.
// - Object: 값 byte가 없고 objectSlot이 객체 표 번호다(Object·DataPort).
enum class PlumeCollectionValueForm : uint8 {
    Plain,
    Position,
    Object,
};

// 형식 컬렉션 매개변수 표 원소 하나를 인스턴스에 묶은 풀이다(Docs/Design/Plume/
// 12-GameplayIntegration/12.12-Pu11a2CollectionRuntime.ko.md 12.12.6절). 묶을 때 한 번 만들고
// tick은 이름을 비교하지 않는다.
// - store: 인스턴스 collections의 번호(형식 컬렉션 표 차례)다.
// - offset: 저장소 값 byte 안의 자리다(Object면 0).
// - objectSlot: Object·DataPort 매개변수의 객체 표 번호다. 그 밖은 −1이다.
// - type: 매개변수 타입이다(형식 표와 같다).
struct PlumeCollectionRead {
    int32 store = -1;
    uint32 offset = 0;
    PlumeCollectionValueForm form = PlumeCollectionValueForm::Plain;
    int32 objectSlot = -1;
    PlumeTypeId type;
};

// data의 컬렉션 매개변수 표 원소마다 stores(형식 컬렉션 표 차례)에서 풀이를 만들어 out에 쓴다.
// system은 오류 글에 쓰는 시스템 이름이다.
//
// 사용 예:
//   Array<PlumeCollectionRead> reads(allocator);
//   if (auto made = PlumeResolveCollectionReads(data, stores, "FX_Rain", reads); !made) { ... }
//
// 오류(out은 비움):
// - stores 수가 data.collections 수와 다르거나 null 원소가 있으면 InvalidArgument.
// - 저장소 레이아웃 asset이 형식 표 asset과 다르면 InvalidArgument.
// - 매개변수 이름이 저장소에 없거나 타입이 다르면 CorruptData와 Error(레이아웃이 바뀐 뒤 시스템 새
//   판이 오기 전 — 12.12.8절).
// - 형식 표의 컬렉션 번호가 범위 밖이면 CorruptData.
// - DataPort 매개변수의 slot에 포트 실행 객체가 없으면 CorruptData.
// - OutOfMemory.
ROCKS_PLUME_API Result<void>
PlumeResolveCollectionReads(const PlumeCompiledSystemData& data,
                            Span<const SharedPtr<PlumeCollectionStore>> stores, StringView system,
                            Array<PlumeCollectionRead>& out) noexcept;

} // namespace rocks
