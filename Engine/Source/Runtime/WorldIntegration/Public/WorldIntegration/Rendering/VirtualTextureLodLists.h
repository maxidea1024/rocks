#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <RenderData/RenderVirtualTextureLods.h>
#include <World/Materials/SceneMaterialRef.h>
#include <WorldIntegration/Meshes/MeshRenderInfo.h>

namespace rocks {

class AssetLease;
class FrameArena;
class MeshComponent;
class RenderSceneConnection;

// LOD 목록 하나를 만들 메시다. LOD는 firstLod부터 lodCount개다.
struct VirtualTextureLodSource {
    AssetId mesh;
    // 컴포넌트가 쥔 메시의 판이다(RenderMeshKey::version).
    ObjectHandle version;
    uint32 firstLod = 0;
    uint32 lodCount = 0;

    bool operator==(const VirtualTextureLodSource&) const noexcept = default;
};

// 런타임 가상 텍스처에 그리는 물체의 LOD를 모두 올리고 렌더러로 보낼 목록을 만든다(Docs/Design/
// VirtualTexture 6.2.1절). RenderSceneSubsystem이 하나를 가진다. 목록은 사용자를 세어 나눠 쓴다:
// LOD만 바뀐 인스턴스는 앞 인스턴스의 목록을 그대로 쓰고, 렌더러가 옛 목록을 놓을 때까지 그 메시와
// 머티리얼을 남긴다.
//
// 사용 예(RenderSceneSubsystem 안):
//   auto list = lists_.Create(source);                       // 사용자 하나
//   lists_.Prepare(list.Value(), connection, lease, mesh);   // 끝날 때까지 프레임마다
//   if (lists_.IsComplete(id) && lists_.IsSendable(id, connection)) { lists_.Build(arena, id); }
//   lists_.Release(id);                                      // id는 None이 된다
//   lists_.Flush(connection);                                // 놓은 목록의 자원을 놓는다
//
// 스레드: World의 게임 스레드 전용이다. BuildFrame과 Commit 사이에는 Build만 부른다.
class ROCKS_WORLDINTEGRATION_API VirtualTextureLodLists {
public:
    static constexpr uint32 None = NumericLimits<uint32>::Max();

    explicit VirtualTextureLodLists(Allocator& allocator) noexcept;

    VirtualTextureLodLists(const VirtualTextureLodLists&) = delete;
    VirtualTextureLodLists& operator=(const VirtualTextureLodLists&) = delete;

    // 새 목록이다. 사용자는 하나다. 오류: LOD가 없거나 RenderMaxVirtualTextureLods보다 많으면
    // InvalidArgument, 할당 실패.
    Result<uint32> Create(const VirtualTextureLodSource& source) noexcept;

    // 사용자를 하나 더한다. None이면 무동작이다. 받은 번호를 돌려준다.
    uint32 AddUser(uint32 list) noexcept;

    // 사용자 하나를 빼고 list를 None으로 만든다. 마지막이면 다음 Flush가 자원을 놓는다.
    void Release(uint32& list) noexcept;

    const VirtualTextureLodSource& SourceOf(uint32 list) const noexcept;

    // LOD를 올리고 섹션 머티리얼을 잡는다. 모두 준비되거나 실패하면 목록이 끝난다. 실패한 LOD는
    // 빼고 Warning을 한 번 낸다. 없는 머티리얼의 섹션은 Warning과 함께 null로 둔다. held는
    // source.version의 lease다. 오류: 메시를 잡지 못했거나 할당에 실패했다. 다음에 다시 부르면
    // 이어서 한다.
    Result<void> Prepare(uint32 list, RenderSceneConnection& connection, const AssetLease* held,
                         const MeshComponent& component) noexcept;

    bool IsComplete(uint32 list) const noexcept;

    // 끝난 목록에 LOD가 있는가다. 모두 실패했으면 거짓이다.
    bool HasLods(uint32 list) const noexcept;

    // 목록의 섹션 머티리얼이 component가 지금 쓰는 것과 같은가다. 끝나지 않은 목록은 거짓이다.
    bool HasMaterialsOf(uint32 list, const RenderSceneConnection& connection,
                        const MeshComponent& component) const noexcept;

    // 실패해 기본 머티리얼로 그리는 섹션이 있으면 그 머티리얼로 isRecovered(ref)를 부른다. 하나라도
    // 참이면 참이다.
    template <class Predicate>
    bool HasRecovered(uint32 list, Predicate&& isRecovered) const noexcept {
        const List& entry = *lists_[list];
        for (usize index = 0; index < entry.materials.Size(); ++index) {
            if (entry.materialIds[index].IsNull() && !entry.materials[index].IsNull() &&
                isRecovered(entry.materials[index])) {
                return true;
            }
        }

        return false;
    }

    // 준비된 LOD마다 visit(메시, 섹션 머티리얼)을 부른다. list가 None이면 무동작이다.
    template <class Visitor>
    void ForEachReadyLod(uint32 list, Visitor&& visit) const noexcept {
        if (list == None) {
            return;
        }

        const List& entry = *lists_[list];
        for (const Lod& lod : entry.lods) {
            if (lod.state == LodState::Ready) {
                visit(lod.mesh, Span<const SceneMaterialRef>(
                                    entry.materials.Data() + lod.firstMaterial, lod.materialCount));
            }
        }
    }

    // ForEachReadyLod가 줄 것이 달라질 때마다 바뀐다. 목록마다 달라서 같은 번호를 다시 쓰는 목록도
    // 구분한다. None은 0이다.
    uint64 RevisionOf(uint32 list) const noexcept {
        return list != None ? lists_[list]->revision : 0;
    }

    // 끝난 목록의 메시와 머티리얼이 모두 렌더러에 갔거나 이번 packet에 실렸는가다.
    bool IsSendable(uint32 list, const RenderSceneConnection& connection) const noexcept;

    // 끝난 목록을 arena에 옮긴다. 오류: arena 부족.
    Result<Span<const render::RenderVirtualTextureLod>> Build(FrameArena& arena,
                                                              uint32 list) const noexcept;

    // 사용자가 없는 목록의 자원을 놓는다.
    void Flush(RenderSceneConnection& connection) noexcept;

    // 쓰는 목록 수다(진단과 시험).
    uint32 Count() const noexcept {
        return liveCount_;
    }

private:
    enum class LodState : uint8 {
        Loading,
        Ready,
        // 실패했거나 비었다. 목록에 넣지 않는다.
        Dropped
    };

    struct Lod {
        LodState state = LodState::Loading;
        RenderMeshKey mesh{};
        render::RenderMeshId id;
        bool meshUsed = false;
        // 머티리얼을 모두 잡았는가다. materials[firstMaterial]부터 materialCount개다.
        bool materialsUsed = false;
        uint32 firstMaterial = 0;
        uint32 materialCount = 0;
    };

    struct List {
        explicit List(Allocator& allocator) noexcept
            : lods(allocator), materials(allocator), materialIds(allocator) {
        }

        VirtualTextureLodSource source;
        uint32 users = 0;
        uint64 revision = 0;
        bool complete = false;
        Array<Lod> lods;
        // 잡은 것만 있다. 머티리얼이 없거나 잡을 수 없는 섹션은 null이고, 실패한 머티리얼은 id만
        // null이다.
        Array<SceneMaterialRef> materials;
        Array<render::RenderMaterialId> materialIds;
    };

    // 끝나지 않았으면 Loading으로 남긴다.
    Result<void> PrepareLod(List& list, Lod& lod, RenderSceneConnection& connection,
                            const AssetLease* held, const MeshComponent& component) noexcept;
    // slots의 머티리얼을 모두 잡거나 하나도 잡지 않는다.
    static Result<void> UseMaterials(List& list, Lod& lod, RenderSceneConnection& connection,
                                     Span<const uint32> slots,
                                     const MeshComponent& component) noexcept;
    static bool AreMaterialsReady(List& list, const Lod& lod,
                                  const RenderSceneConnection& connection) noexcept;

    Allocator& allocator_;
    // 놓은 자리는 null이다.
    Array<UniquePtr<List>> lists_;
    Array<uint32> freeLists_;
    // 사용자가 없어 Flush를 기다리는 목록이다.
    uint32 releasedCount_ = 0;
    uint32 liveCount_ = 0;
    uint64 lastRevision_ = 0;
};

} // namespace rocks
