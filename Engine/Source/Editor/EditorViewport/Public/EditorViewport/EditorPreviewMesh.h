#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <World/SceneComponent.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

// 미리보기에 놓는 메시의 종류다.
enum class EditorPreviewMeshKind : uint8 {
    Static,
    // 스킨 메시다. 애니메이션 없이 기준 자세로 보인다.
    Skeletal
};

// 미리보기 메시의 지금 상태다.
struct EditorPreviewMeshState {
    // 로드를 기다린다.
    bool isPending = false;
    // 메시가 올라와 그릴 수 있다. 둘 다 거짓이면 로드에 실패했거나 메시가 없다.
    bool isLoaded = false;
    // 머티리얼 슬롯 수다(로드 전이면 0).
    usize slots = 0;
    // 지금 그리는 LOD다.
    int32 lod = 0;
    // World 경계다(로드 전이면 빈 값이다).
    ComponentBounds bounds{};
};

// 미리보기 World에 놓는 메시 하나다(Docs/Design/RocksStrata 48.4절 6 — 메시·머티리얼 편집기가
// 함께 쓴다). 정적 메시와 스킨 메시를 바꿔 보일 수 있다.
//
// 사용 예:
//   EditorPreviewMesh mesh(allocator);
//   if (auto shown = mesh.Show(scene.GetWorld(), EditorPreviewMeshKind::Skeletal, hero); !shown) {
//       return shown;
//   }
//   world.With<MeshComponent>(mesh.Component(), ...);   // 머티리얼·회전·보이기
//   ...프레임마다(PreviewWorldFrameClient): mesh.Update(0);...
//   mesh.Forget();   // World를 부수기 전
//
// 수명: World는 Show부터 Forget까지 산다. 스레드: UI 스레드 전용이다.
class ROCKS_EDITORVIEWPORT_API EditorPreviewMesh {
public:
    explicit EditorPreviewMesh(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    EditorPreviewMesh(const EditorPreviewMesh&) = delete;
    EditorPreviewMesh& operator=(const EditorPreviewMesh&) = delete;

    // world에 mesh를 보인다. kind가 앞과 같으면 있던 컴포넌트의 메시만 바꾼다. 다르면 새 액터로
    // 바꾸므로 Component()가 달라지고, 머티리얼·회전·보이기를 다시 정해야 한다. mesh가 null이면
    // 아무것도 보이지 않는다. World의 hook 밖에서 부른다. 오류: 액터 만들기의 오류, 할당 실패.
    // 액터를 만들지 못하면 앞의 것이 남는다. 메시 로드 실패는 오류가 아니다(Read로 본다).
    Result<void> Show(World& world, EditorPreviewMeshKind kind, AssetId mesh) noexcept;

    // World를 잊는다. 액터는 World와 함께 사라진다.
    void Forget() noexcept;

    // LOD를 고르고 스킨 메시의 자세를 맞춘다. 미리보기 World는 Tick하지 않으므로 프레임마다
    // 부른다. forcedLodModel은 0이면 자동, n + 1이면 LOD n이다(UE ForcedLodModel). 오류: 메시가
    // 없으면 NotReady, 음수면 InvalidArgument, skinning 할당 실패.
    Result<void> Update(int32 forcedLodModel) noexcept;

    // 지금 상태다(메시를 놓지 않았으면 기본값).
    EditorPreviewMeshState Read() const noexcept;

    // 메시 컴포넌트다(StaticMeshComponent나 SkeletalMeshComponent — 둘 다 MeshComponent다). 없으면
    // null handle이다.
    ObjectHandle Component() const noexcept {
        return component_;
    }

    EditorPreviewMeshKind Kind() const noexcept {
        return kind_;
    }

private:
    // kind의 액터를 만들어 액터와 컴포넌트를 준다.
    Result<void> Spawn(World& world, EditorPreviewMeshKind kind, ObjectHandle& actor,
                       ObjectHandle& component) noexcept;
    Result<void> Assign(AssetId mesh) noexcept;

    Allocator& allocator_;
    World* world_ = nullptr;
    EditorPreviewMeshKind kind_ = EditorPreviewMeshKind::Static;
    ObjectHandle actor_{};
    ObjectHandle component_{};
    // World가 Tick하지 않으므로 skinning 갱신 번호를 스스로 센다.
    uint64 skinningFrame_ = 0;
};

} // namespace rocks::editor
