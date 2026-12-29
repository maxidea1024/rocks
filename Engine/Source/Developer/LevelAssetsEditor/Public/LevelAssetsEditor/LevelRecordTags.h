#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <LevelAssetsEditor/LevelNodeTagSink.h>
#include <Object/InstancedStruct.h>
#include <ObjectSerialization/ObjectGraph.h>

// 레벨과 prefab에 저장하는 struct의 값을 색인 태그로 내는 hook이다(Docs/Design/Prefab
// 16.44절). 에셋을 열지 않고 어느 값이 쓰였는지 찾을 때 쓴다. 예: 애니메이션 슬롯의 이름을 바꾸기
// 전에 그 이름을 적은 레벨과 prefab을 찾는다.
//
// 객체가 아니라 저장할 기록을 읽는다. 그래서 본문의 노드뿐 아니라 variant, 중첩, 배치가 덮어쓴
// 값과 추가한 노드도 찾는다. 기준 prefab에서 물려받은 값과 클래스 기본값은 기록에 없으므로 내지
// 않는다.
//
// 스레드: 편집기 패키지 집합의 소유 스레드 전용이다.
namespace rocks {

// 읽지 못한 기록이 있을 때 LevelRecordTagsHook::unreadableKey의 값이다.
inline constexpr StringView LevelRecordUnreadableTagValue = "true";

// struct 타입의 기록 태그 hook이다(LevelRecordTagsExtension의 확장 값). 글은 등록보다 오래 산다.
struct LevelRecordTagsHook {
    // collect가 준 값의 태그 키다.
    StringView key;
    // 저장한 기록에 값이 하나도 없을 때 key로 내는 값이다. 이 태그가 없으면 hook이 생기기 전에
    // 저장한 에셋이다.
    StringView noneValue;
    // 읽지 못한 기록이 있을 때만 내는 태그의 키다.
    StringView unreadableKey;
    // record(등록한 struct의 Record 전체)의 값을 values에 더한다. 순서와 중복은 자유다. 태그에
    // 담을 수 없게 긴 값(PackageMaxStringBytes 초과)은 읽지 못한 것으로 친다. 읽을 수 없는
    // 기록이면 거짓을 준다. 옛 버전의 기록일 수도 있으므로 버전을 보지 말고 필드 ID와 wire
    // 형식으로 찾는다. 오류는 그대로 저장의 오류가 된다.
    Result<bool> (*collect)(Allocator& allocator, Span<const uint8> record,
                            Array<String>& values) noexcept = nullptr;
};

// struct 타입의 기록 태그 hook을 찾는 타입별 확장 종류다. 확장 값은 const LevelRecordTagsHook*다.
inline constexpr Guid LevelRecordTagsExtension{0x4c5245434f524454ull, 0x4147533101ull};

// structType의 기록 태그 hook을 table에 등록한다. hook은 등록보다 오래 산다(상수로 둔다). 하위
// 타입의 기록에는 쓰이지 않는다.
//
// 배열의 원소, Map의 값, Optional, InstancedStruct처럼 struct가 통째로 저장되는 자리에만 쓰는
// 타입이어야 한다. 그냥 struct 하나인 필드는 덮어쓴 멤버만 따로 저장되어 hook이 불리지 않는다.
//
// 사용 예:
//   constexpr LevelRecordTagsHook Hook{SlotKey, "None", SlotUnreadableKey, &ReadSlot};
//   auto tags = RegisterLevelRecordTags(table, GeneratedType<AnimationSlotLayer>::Id(), Hook);
//
// 오류: 0 structType, 빈 칸, 저장이 스스로 내는 키나 파생 에셋 태그의 키 InvalidArgument,
// AssetTypeHookTable::Register의 오류(같은 타입 두 번 AlreadyExists 등).
ROCKS_LEVELASSETSEDITOR_API Result<AssetTypeHookRegistration>
RegisterLevelRecordTags(AssetTypeHookTable& table, TypeId structType,
                        const LevelRecordTagsHook& hook) noexcept;

// wireType의 값 하나에 든 struct 기록마다 hook을 불러 태그를 sink에 모은다. 걷지 못한 자리가
// 있으면 모든 hook의 unreadableKey를 낸다.
//
// 오류: 손상된 기록 CorruptData, hook의 오류(Error 로그), 할당 실패.
ROCKS_LEVELASSETSEDITOR_API Result<void>
CollectLevelRecordTags(Allocator& allocator, const AssetTypeHookTable& table, uint32 wireType,
                       Span<const uint8> payload, LevelNodeTagSink& sink) noexcept;

// 본문 그래프 bytes(NodeTable이 있는 graph v2)의 노드 기록을 모두 걷는다. 오류는
// CollectLevelRecordTags와 ReadGraphNodeTable의 것이다.
ROCKS_LEVELASSETSEDITOR_API Result<void>
CollectLevelGraphRecordTags(Allocator& allocator, const AssetTypeHookTable& table,
                            Span<const uint8> bytes, const ObjectGraphLimits& limits,
                            LevelNodeTagSink& sink) noexcept;

// 등록된 hook마다 sink에 그 키의 태그가 없으면 noneValue의 태그를 더한다. 저장할 기록을 모두 걸은
// 뒤 한 번 부른다.
//
// 사용 예:
//   auto tags = CollectLevelGraphRecordTags(allocator, table, body, limits, sink);
//   tags = tags ? CollectLevelPlacementRecordTags(allocator, table, placements, sink) : tags;
//   tags = tags ? FinishLevelRecordTags(allocator, table, sink) : tags;
//
// 오류: 할당 실패.
ROCKS_LEVELASSETSEDITOR_API Result<void> FinishLevelRecordTags(Allocator& allocator,
                                                               const AssetTypeHookTable& table,
                                                               LevelNodeTagSink& sink) noexcept;

// 배치 원소의 기록 태그 hook이다(LevelPlacementRecordTagsExtension의 확장 값). 원소가 byte로 들고
// 있는 기록은 본문을 걸어도 보이지 않으므로 원소 타입의 모듈이 걷는다.
struct LevelPlacementRecordTagsHook {
    // element(등록한 타입의 원소)가 든 기록마다 CollectLevelRecordTags를 부른다.
    Result<void> (*collect)(Allocator& allocator, const AssetTypeHookTable& table,
                            const InstancedStruct<>& element,
                            LevelNodeTagSink& sink) noexcept = nullptr;
};

// 배치 원소 타입의 기록 태그 hook을 찾는 타입별 확장 종류다. 확장 값은
// const LevelPlacementRecordTagsHook*다.
inline constexpr Guid LevelPlacementRecordTagsExtension{0x4c504c5245435447ull, 0x5046313644ull};

// 배치 원소 타입 elementType의 hook을 table에 등록한다. hook은 등록보다 오래 산다(상수로 둔다).
// 오류: 0 elementType, null collect InvalidArgument, AssetTypeHookTable::Register의 오류.
ROCKS_LEVELASSETSEDITOR_API Result<AssetTypeHookRegistration>
RegisterLevelPlacementRecordTags(AssetTypeHookTable& table, TypeId elementType,
                                 const LevelPlacementRecordTagsHook& hook) noexcept;

// placements(레벨의 배치 기록)의 원소마다 그 타입의 hook을 부른다. hook이 없는 타입은 타입마다
// Warning을 남기고, 모든 기록 태그 hook의 unreadableKey를 낸다. 빈 원소는 건너뛴다. 등록된 기록
// 태그 hook이 없으면 아무것도 하지 않는다.
//
// 오류: hook의 오류(Error 로그), 할당 실패.
ROCKS_LEVELASSETSEDITOR_API Result<void>
CollectLevelPlacementRecordTags(Allocator& allocator, const AssetTypeHookTable& table,
                                Span<const InstancedStruct<>> placements,
                                LevelNodeTagSink& sink) noexcept;

} // namespace rocks
