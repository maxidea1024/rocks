#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/PackageWriter.h>
#include <Core/Containers/Array.h>
#include <LevelAssets/LevelAsset.h>
#include <World/EntityRef.h>
#include <World/World.h>

// 레벨 componentData 행의 에디터 저장·열기 단계다(Docs/Design/LevelPackage/07-ComponentData.ko.md
// 7.3절 — native 편집 데이터, NativeEditDataPurpose::LevelSave). SaveLevel·SaveLevelCopy·OpenLevel·
// 행 버리기가 함께 쓴다.
namespace rocks {

class WorldBodyStage;

} // namespace rocks

namespace rocks::level_detail {

// 저장할 행 하나다. stage가 참이면 bytes를 새 bulk로 둔다(아니면 row.data가 이미 최종 값 — 빈
// ref이거나 이전 저장의 같은 hash 행을 이어 쓴다).
struct LevelComponentDraft {
    explicit LevelComponentDraft(Allocator& allocator) noexcept : row(allocator), bytes(allocator) {
    }

    LevelComponentData row;
    Array<uint8> bytes;
    bool stage = false;
};

// rows를 out 끝에 깊게 복사한다(String 경로 포함). 오류: 할당 실패(out은 호출 전 길이).
Result<void> CopyLevelComponentRows(Span<const LevelComponentData> rows,
                                    Array<LevelComponentData>& out) noexcept;

// 저장 행을 만든다(7.3절 저장 1–3): nodes(편집 구성 본문 노드)마다 write hook이 있으면 키를
// world.MakeEntityRef(node, level)로 만들고 WriteNodeNativeEditData(LevelSave)로 byte를 얻는다.
// previous(이전 저장 행 — 키 순)에 같은 키·같은 hash 행이 있으면 그 bulk를 이어 쓰고, 0 byte는 빈
// ref다. out은 키 순이다.
//
// 오류(모두 Error 로그): hook 노드가 Actor 아래가 아님 InvalidArgument, 같은 키 둘 InvalidArgument,
// 행 byte가 MaxLevelBodyBytes 초과 CapacityExceeded, hook·타입 조회 오류, 할당 실패.
Result<void> DraftLevelComponentData(Allocator& allocator, World& world, ObjectHandle level,
                                     AssetId asset, Span<const ObjectHandle> nodes,
                                     Span<const LevelComponentData> previous,
                                     Array<LevelComponentDraft>& out) noexcept;

// 배치가 펼친 Actor(Level::SpawnedActors)와 그 아래 객체 가운데 write hook이 있는 객체마다
// Warning을 남긴다(7.3절 — 그 데이터는 레벨에 저장되지 않는다). 찾기 오류도 Warning이다(저장을 막지
// 않는다).
void WarnExpandedLevelComponentData(World& world, ObjectHandle level, AssetId asset) noexcept;

// drafts의 stage 행을 set에 새 bulk로 두고 최종 행을 rows(키 순)에 채운다. 새로 둔 ref는 staged에
// 붙인다. 실패하면 이 호출이 둔 bulk를 떼고 그 오류다(할당 실패·저장소 오류).
Result<void> StageLevelComponentData(EditorPackageSet& set, AssetId asset,
                                     Array<LevelComponentDraft>& drafts,
                                     Array<LevelComponentData>& rows,
                                     Array<BulkDataRef>& staged) noexcept;

// staged bulk를 뗀다(실패는 Error 로그).
void UnstageLevelComponentData(EditorPackageSet& set, AssetId asset,
                               Span<const BulkDataRef> staged) noexcept;

// 열기 전에 읽어 둔 행 하나다(키·타입·푼 byte). 읽기·풀기 실패는 readError에 둔다(대조가 Warning과
// 실패 수로 알린다).
struct LevelComponentPending {
    explicit LevelComponentPending(Allocator& allocator) noexcept
        : key(allocator), bytes(allocator) {
    }

    EntityRef key;
    Guid type;
    Array<uint8> bytes;
    ErrorCode readError = ErrorCode::None;
};

// rows(형식 검사를 마친 행)의 byte를 source에서 읽어 풀어 out에 둔다(빈 ref는 0 byte). 행 하나의
// 읽기·풀기 실패는 그 행의 readError다. 오류: 할당 실패.
Result<void> ReadLevelComponentRows(PackageBulkSource& source, Span<const LevelComponentData> rows,
                                    Array<LevelComponentPending>& out) noexcept;

// 본문 해석이 건너뛴 사라진 선언 Component의 행을 가르는 표다(Docs/Design/Prefab/
// 39-VanishedSubobjects.ko.md 16.46.5절). 사라진 부분의 이름은 파일에 없으므로 Actor와 타입으로
// 찾는다. 행의 경로가 풀리지 않거나 다른 타입의 객체로 풀릴 때만 Take를 부른다.
//
// 사용 예:
//   LevelVanishedRows vanished(allocator);
//   if (auto read = vanished.Collect(*stage, registry, access); !read) { ... }   // Commit 뒤
//   if (vanished.Take(row.entity, row.type)) { ... }   // 이 행은 버린다
class LevelVanishedRows {
public:
    explicit LevelVanishedRows(Allocator& allocator) noexcept : rows_(allocator) {
    }

    // stage의 사라진 노드를 Actor와 타입으로 모은다(이전 내용은 지운다). 오류: 노드를 만들기 전
    // InvalidArgument, 객체 접근 오류, 할당 실패.
    Result<void> Collect(const WorldBodyStage& stage, ObjectRegistry& registry,
                         const ObjectAccessContext& access) noexcept;

    // entity의 Actor에 type의 사라진 노드가 남아 있으면 하나를 쓰고 참이다. 노드 하나는 행 하나만
    // 설명한다(나머지 맞지 않는 행은 그대로 실패로 남는다).
    bool Take(const Guid& entity, const TypeId& type) noexcept;

private:
    struct Entry {
        Guid entity;
        TypeId type;
        bool taken = false;
    };

    Array<Entry> rows_;
};

// 대조 결과다(7.3절 열기 3·4).
struct LevelComponentMatch {
    // 대조·적용에 실패한 행 수다(Warning — 열기는 읽기 전용).
    uint32 failed = 0;
    // 건너뛴 노드(LP9)의 행이라 대조하지 않은 수다(Info).
    uint32 skipped = 0;
    // write hook이 있는데 행이 없는 노드 수다(Info — 형의 생성 상태).
    uint32 missing = 0;
    // 클래스가 더는 선언하지 않는 Component의 행이라 버린 수다(Warning 하나 — 읽기 전용이 아니다).
    uint32 vanished = 0;
};

// rows를 level(registry의 편입 전 Level) 아래 노드에 찾아 ReadNodeNativeEditData(LevelSave)로
// 읽는다. 실패마다 Warning이고 failedRows가 있으면 그 행 색인을 붙인다. skippedNodes는 해석이
// 건너뛴 노드와 저장한 클래스가 등록되지 않아 기본값으로 둔 선언 subobject의 수다(LP9 — 그 형의
// 행과 소유 Actor가 없는 행을 대조에서 뺀다). vanished는 사라진 선언 Component의 표다(그 행은
// 버린다). 오류: Actor 표 만들기의 오류, 할당 실패.
Result<void> MatchLevelComponentRows(Allocator& allocator, ObjectRegistry& registry,
                                     const ObjectAccessContext& access, ObjectHandle level,
                                     AssetId asset, Span<const LevelComponentPending> rows,
                                     uint32 skippedNodes, LevelVanishedRows& vanished,
                                     LevelComponentMatch& out, Array<usize>* failedRows) noexcept;

} // namespace rocks::level_detail
