#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AssetIndex;
class World;

namespace config {

class ConfigContext;

} // namespace config

} // namespace rocks

namespace rocks::editor {

class EditorAssetSession;
class MeshBatchProgress;
struct ComponentEditTarget;
struct MeshBatchSummary;

// 묶기 일의 재료다. 포인터는 일하는 동안 살아 있어야 한다.
struct MeshBatchJobArgs {
    // 필수다. 열린 세션이어야 한다.
    EditorAssetSession* assets = nullptr;
    // 설정 문맥이다(null이어도 된다).
    config::ConfigContext* settings = nullptr;
    // 진행을 받을 곳이다(null이면 묻지 않고 끝까지 한다).
    MeshBatchProgress* progress = nullptr;
};

// 메뉴가 시키는 레벨 메시 묶기다(Docs/Design/RocksStrata 58.5절 — UE LevelInstanceEditor의 Packed
// Level 명령). 화면이 없다. 이 일을 하며 연 패키지는 묶음마다 닫는다. 하나가 실패해도 나머지를
// 계속하고, 결과는 요약에 모은다. 게임 스레드 전용이다.
//
// 사용 예:
//   MeshBatchSummary summary(allocator);
//   MeshBatchJobs jobs(allocator, {.assets = &session, .settings = settings});
//   jobs.UpdatePrefabs(prefabs.View(), false, summary);
//   ShowMeshBatchNotice(notifications, allocator, summary);
class MeshBatchJobs final {
public:
    MeshBatchJobs(Allocator& allocator, const MeshBatchJobArgs& args) noexcept;

    // level을 묶어 path에 새 prefab으로 저장한다. 에셋 조작 기록 하나다(되돌리면 휴지통으로 간다).
    // 실패하면 만든 prefab을 되돌리고 null id를 돌려준다. 까닭은 요약에 있다. 이미 쓰는 경로면
    // AlreadyExists로 실패한다.
    AssetId Create(AssetId level, StringView path, MeshBatchSummary& out) noexcept;

    // prefab마다 원본을 다시 묶는다. force가 아니면 내용이 같은 것은 쓰지 않는다. 묶음이 아닌
    // prefab은 실패로 센다(NotFound).
    void UpdatePrefabs(Span<const AssetId> prefabs, bool force, MeshBatchSummary& out) noexcept;

    // 열린 레벨에 놓인 묶음 Actor를 제자리에서 다시 묶는다. Actor마다 되돌리기 하나다. target은
    // 그 레벨의 편집 문서다.
    void RebuildActors(const ComponentEditTarget& target, Span<const ObjectHandle> actors,
                       bool force, MeshBatchSummary& out) noexcept;

private:
    // 묶음 하나를 시작해도 되는지다. 거짓이면 요약에 그만둠을 적었다.
    bool Enter(StringView name, MeshBatchSummary& out) noexcept;
    void Leave() noexcept;
    // 원본을 묶어 prefab에 저장한다. 실패는 요약에 적는다.
    bool Save(AssetId level, AssetId prefab, StringView name, bool force,
              MeshBatchSummary& out) noexcept;
    void RebuildActor(const ComponentEditTarget& target, ObjectHandle actor, StringView name,
                      bool force, MeshBatchSummary& out) noexcept;

    Allocator& allocator_;
    EditorAssetSession& assets_;
    config::ConfigContext* settings_;
    MeshBatchProgress* progress_;
};

// world의 묶음 Actor를 찾아 out에 붙인다(prefab에 속한 것은 뺀다 — 그 prefab을 다시 묶는다).
// 오류: 할당 실패.
Result<void> CollectMeshBatchActors(World& world, Array<ObjectHandle>& out) noexcept;

// actor가 제자리에서 다시 묶을 수 있는 묶음 Actor인지다.
bool IsMeshBatchActor(World& world, ObjectHandle actor) noexcept;

// level이 직접 쓰는 묶음 prefab을 out에 붙인다. 저장된 색인을 읽는다. 색인에 없는 레벨이면
// 아무것도 붙이지 않는다. 오류: 할당 실패.
Result<void> CollectUsedMeshBatches(Allocator& allocator, const AssetIndex& index, AssetId level,
                                    Array<AssetId>& out) noexcept;

} // namespace rocks::editor
