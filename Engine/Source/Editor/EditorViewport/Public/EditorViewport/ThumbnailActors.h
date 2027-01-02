#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <World/SceneComponent.h>

namespace rocks::editor {

class AssetThumbnailStage;

// 썸네일 무대에 놓은 Actor들이다(Docs/Design/RocksStrata 52.4절 15). 보이는 메시를 모으고, 로드를
// 기다리고, 모두 담도록 카메라를 맞춘다. 무대에 Actor를 놓아 그리는 일감(Prefab, 식생 타입)이 함께
// 쓴다. 메시 에셋 하나면 MakeMeshThumbnail이 낫다.
//
// 사용 예(AssetThumbnailJob):
//   Prepare(size): if (!isPlaced_) { ...World에 놓는다...; actors_.Take(Move(spawned)); }
//                  size = {size_, size_};  return actors_.Frame();
//   Draw(target):  return stage_.Draw(target);
//
// 수명: stage는 이 객체보다 오래 산다. 부수면 Actor를 무대에서 거둔다. 스레드: UI 스레드 전용이다.
class ROCKS_EDITORVIEWPORT_API ThumbnailActors {
public:
    ThumbnailActors(Allocator& allocator, AssetThumbnailStage& stage) noexcept;
    ~ThumbnailActors() noexcept;

    ThumbnailActors(const ThumbnailActors&) = delete;
    ThumbnailActors& operator=(const ThumbnailActors&) = delete;

    // 무대의 World에 놓은 actors를 받고 보이는 메시를 모은다. 한 번만 부른다. 실패해도 거두는 것은
    // 이 객체가 한다. 게임에서 숨는 것은 숨긴다. 오류: 보이는 메시가 하나도 없음 Unsupported, 두
    // 번째 호출 AlreadyExists, 할당 실패, World::GetComponents의 오류.
    Result<void> Take(Array<ObjectHandle>&& actors) noexcept;

    // 메시와 재질의 로드가 끝났으면 카메라를 맞추고 참이다. 아직이면 거짓이고, 다음 프레임에 다시
    // 부른다. 오류: 메시를 하나도 로드하지 못함 Unsupported, AssetThumbnailStage::Frame의 오류.
    Result<bool> Frame() noexcept;

private:
    Result<void> CollectMeshes(ObjectHandle actor) noexcept;
    bool IsMesh(ObjectHandle component) noexcept;
    Result<bool> AreMeshesReady() noexcept;
    Result<void> AddBounds(ObjectHandle mesh, Optional<ComponentBounds>& bounds) noexcept;

    Allocator& allocator_;
    AssetThumbnailStage& stage_;
    Array<ObjectHandle> actors_;
    Array<ObjectHandle> meshes_;
};

} // namespace rocks::editor
