#pragma once

#include <AssetDatabase/AssetDatabaseLock.h>
#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <HlodBuild/HlodActorRequest.h>
#include <HlodBuild/HlodPublishTarget.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <PrefabEditor/EditorLevelWorld.h>

namespace rocks {

// 게시할 HLOD 레벨이다(Docs/Design/Hlod 3.6절의 4). 앞 HLOD 레벨의 HlodActor를 이어받아 다시 구운
// 것만 갈아 끼우고 새 에셋으로 저장한다. 앞 레벨의 파일은 고치지 않는다. 다음 단계의 소스와
// content도 이 World의 Actor에서 읽는다.
//
// 사용 예:
//   HlodLevelDraft draft(allocator);
//   auto opened = draft.Open(desc, data.hlodLevel.asset);
//   ... draft.Find(entity)가 있고 key가 같으면 그대로 둔다. 아니면 draft.Put(request) ...
//   auto retained = draft.Retain(entities);
//   auto level = draft.Save(lock, target);
//
// 스레드: 편집기 게임 스레드(EditorPackageSet 소유 스레드) 전용이다.
class ROCKS_HLODBUILD_API HlodLevelDraft {
public:
    explicit HlodLevelDraft(Allocator& allocator) noexcept;

    HlodLevelDraft(const HlodLevelDraft&) = delete;
    HlodLevelDraft& operator=(const HlodLevelDraft&) = delete;

    // World를 만들고 앞 HLOD 레벨 previous를 연다. previous가 비었으면 빈 레벨이다. 앞 레벨을
    // 온전히 열지 못하면 Warning을 남기고 빈 레벨로 시작한다. 그때는 이어받을 Actor가 없으므로 모두
    // 다시 굽게 된다. 한 번만 부른다. 오류: 이미 열었음 InvalidArgument, EditorLevelWorld::Open과
    // World::CreateLevel의 오류, 할당 실패.
    Result<void> Open(const EditorLevelWorldDesc& desc, AssetId previous) noexcept;

    // 아래는 Open이 성공한 뒤에 쓴다.
    World& GetWorld() noexcept {
        return world_->Get();
    }

    ObjectHandle Level() const noexcept {
        return level_;
    }

    // entity인 HlodActor다. 없으면 빈 handle이다.
    ObjectHandle Find(const Guid& entity) noexcept;

    // request의 HlodActor를 넣는다. 같은 entity가 있으면 지우고 넣는다. request.level은 보지
    // 않는다. 오류: World::Settle과 MakeHlodActor의 오류. 그때 같은 entity의 Actor는 없다.
    Result<ObjectHandle> Put(const HlodActorRequest& request) noexcept;

    // entities에 없는 HlodActor를 지운다. 오류: World의 오류, 할당 실패.
    Result<void> Retain(Span<const Guid> entities) noexcept;

    // `<target.folder>/Level_<글자>`에 새 에셋으로 저장하고 그 id를 돌려준다. 이 일을 하며 연
    // 패키지는 닫는다. 실패하면 파일이 남지 않거나, 자료가 가리키지 않아 지우는 규칙이 지운다.
    // 오류: PickHlodAssetPath, NewLevelAsset, SaveLevel의 오류.
    Result<AssetId> Save(const AssetDatabaseLock& lock, const HlodPublishTarget& target) noexcept;

private:
    Result<void> OpenWorld(const EditorLevelWorldDesc& desc) noexcept;
    Result<void> OpenPrevious(const EditorLevelWorldDesc& desc, AssetId previous) noexcept;
    Result<AssetId> SaveAs(const AssetDatabaseLock& lock, const HlodPublishTarget& target) noexcept;

    Allocator& allocator_;
    EditorPackageSet* packages_ = nullptr;
    TypeRegistry* types_ = nullptr;
    UniquePtr<EditorLevelWorld> world_;
    ObjectHandle level_{};
};

} // namespace rocks
