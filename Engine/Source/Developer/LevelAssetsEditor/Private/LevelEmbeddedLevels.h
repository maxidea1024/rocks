#pragma once

#include <AssetDatabase/AssetIndex.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <LevelAssets/LevelInstanceActor.h>
#include <LevelAssets/LevelInstanceRow.h>
#include <Object/AssetId.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>

// 스트리밍 레벨에 굽는 안쪽 레벨 찾기다(Docs/Design/WorldStreaming 3.8절 7).
namespace rocks::level_detail {

// entry가 스트리밍 레벨(태그 Level.Streaming)인지다.
bool IsStreamingLevelEntry(const AssetIndexEntry& entry) noexcept;

// 굽는 레벨 인스턴스 표의 순서다: entity (high, low).
bool LevelInstanceRowLess(const LevelInstanceRow& left, const LevelInstanceRow& right) noexcept;

// 따로 읽는 레벨 인스턴스 표의 순서다: entity, 레벨, 자리(한 배치에 여러 행이 있을 수 있다).
bool StandaloneLevelRowLess(const LevelInstanceRow& left, const LevelInstanceRow& right) noexcept;

// 레벨 인스턴스 Actor의 값이다.
struct LevelInstanceValue {
    // LevelInstanceActor가 아니거나 레벨을 고르지 않았으면 비어 있다.
    AssetId level;
    LevelInstanceRuntimeBehavior behavior = LevelInstanceRuntimeBehavior::Embedded;
};

// actor의 레벨 인스턴스 값이다. 오류: 객체 접근 오류.
Result<LevelInstanceValue> LevelInstanceOf(ObjectRegistry& registry,
                                           const ObjectAccessContext& access,
                                           ObjectHandle actor) noexcept;

// 저장 Actor actor가 바깥 레벨에 굽는 레벨 인스턴스면 그 레벨 에셋이다: LevelInstanceActor이고
// runtimeBehavior가 Embedded이며 level이 비지 않았다. 아니면 빈 id다. 저장(태그)과 쿠킹(굽기)이
// 같은 판정을 쓴다. 오류: 객체 접근 오류.
Result<AssetId> EmbeddedLevelOf(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle actor) noexcept;

// actors(저장 본문의 Actor — null은 건너뛴다)의 레벨 인스턴스 가운데 저장한 행이 없거나 행이 다른
// 레벨을 가리키는 첫 것이다(entity와 level만 채운다). 없으면 level이 비어 있다. embedded와
// standalone은 LevelAsset의 embeddedLevels와 standaloneLevels다. 오류: 객체 접근 오류.
Result<LevelInstanceRow> FindUnsavedLevelInstance(ObjectRegistry& registry,
                                                  const ObjectAccessContext& access,
                                                  Span<const ObjectHandle> actors,
                                                  Span<const LevelInstanceRow> embedded,
                                                  Span<const LevelInstanceRow> standalone) noexcept;

// entry 레벨에 굽는 레벨의 색인 항목을 out에 모은다(id 순, 중복 없음): entry가 스트리밍
// 레벨(Level.Streaming)이면 태그 Level.EmbeddedLevel을 되풀이로 따라간 닫힘이고, 아니면 비운다.
// entry 자신은 들지 않는다(자기로 돌아오는 고리는 쿠킹이 진단한다). out의 항목은 index가 바뀌기
// 전까지 산다.
// 오류: 태그가 가리키는 레벨이 색인에 없음 NotFound(Error 로그), 해석할 수 없는 태그 값
// CorruptData(Error 로그), 색인 조회 오류, 할당 실패.
Result<void> CollectEmbeddedLevels(Allocator& allocator, const AssetIndexEntry& entry,
                                   const AssetIndex& index,
                                   Array<const AssetIndexEntry*>& out) noexcept;

// 레벨 인스턴스로 이어진 레벨 하나다.
struct InstancedLevel {
    AssetId id;
    // 색인에 없으면 null이다.
    const AssetIndexEntry* entry = nullptr;
};

// entry가 스트리밍 레벨이면 굽는 레벨과 따로 읽는 레벨(태그 Level.EmbeddedLevel·
// Level.StandaloneLevel)을 되풀이로 따라간 닫힘을 out에 모은다(id 순, entry 자신 빼고). 아니면
// 비운다. 스트리밍 행의 상자가 이 레벨들의 저장에 달렸다(3.10절 5). 색인에 없는 레벨도 든다.
// 오류: 해석할 수 없는 태그 값 CorruptData(Error 로그), 색인 조회 오류, 할당 실패.
Result<void> CollectInstancedLevels(Allocator& allocator, const AssetIndexEntry& entry,
                                    const AssetIndex& index, Array<InstancedLevel>& out) noexcept;

} // namespace rocks::level_detail
