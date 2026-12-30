#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <World/Materials/SceneMaterialRef.h>
#include <World/Terrain/SceneTerrainOverlay.h>

namespace rocks {

class FrameArena;
class RenderMaterialScene;
class RenderSceneConnection;

namespace render {
struct RenderTerrainEditorDisplayUpdate;
} // namespace render

// 지형 component의 편집 표시를 렌더러로 보낸다(Docs/Design/Renderer 45.2.14절 TNR5).
// RenderSceneSubsystem이 하나를 가진다. 표시마다 머티리얼 사용자를 잡고, 모두 준비된 프레임에
// 변경 목록에 싣고, 렌더러가 새 표시를 받아들이면 앞 표시의 사용자를 놓는다. 그때까지 화면에는 앞
// 표시가 남는다.
//
// 스레드: World의 게임 스레드 전용이다. Set·Remove·Prepare·Clear는 BuildFrame과 Commit 사이에
// 부르지 않는다.
//
// 사용 예(RenderSceneSubsystem 안):
//   displays_.Set(component, base, overlays, *connection_);      // SetEditorDisplay
//   displays_.Prepare(*connection_, runtimeMaterialScene_);      // 프레임마다
//   auto updates = displays_.Build(arena, *connection_, sent);   // BuildChanges
//   displays_.Commit(accepted, *connection_);                    // Commit
class ROCKS_WORLDINTEGRATION_API TerrainEditorDisplaySender {
public:
    explicit TerrainEditorDisplaySender(Allocator& allocator) noexcept;

    TerrainEditorDisplaySender(const TerrainEditorDisplaySender&) = delete;
    TerrainEditorDisplaySender& operator=(const TerrainEditorDisplaySender&) = delete;

    // component의 표시를 바꾼다. 두 목록이 모두 비면 없앤다. 아직 보내지 않은 표시는 버린다. 오류:
    // null 머티리얼 InvalidArgument, 연결이 모르는 런타임 머티리얼 NotFound, 자원 요청·할당 실패
    // (앞 표시 그대로).
    Result<void> Set(SlotHandle component, Span<const SceneMaterialRef> baseMaterials,
                     Span<const SceneTerrainOverlay> overlays,
                     RenderSceneConnection& connection) noexcept;

    // component가 장면에서 빠졌다. 머티리얼을 모두 놓는다(렌더러는 지형을 뺄 때 표시도 없앤다).
    void Remove(SlotHandle component, RenderSceneConnection& connection) noexcept;

    // 보낼 표시의 머티리얼이 준비됐는지 본다. 실패한 덧그리기는 표시에서 뺀다. 바탕은 하나라도
    // 실패하면 목록을 모두 비운다(하나만 빼면 뒤의 LOD가 다른 LOD의 머티리얼로 그려진다). 둘 다
    // Warning을 남긴다. runtimeMaterials는 런타임 머티리얼의 로그 이름을 준다.
    void Prepare(RenderSceneConnection& connection,
                 const RenderMaterialScene& runtimeMaterials) noexcept;

    // 준비된 표시를 arena에 만든다. addedComponents의 자리는 지형 component 번호이고, 그 값이
    // 렌더러에 갔거나 이번 packet에 실린 generation이다(0이면 아직 아니다). 그런 component의 표시만
    // 싣는다. 오류: 할당 실패.
    Result<Span<const render::RenderTerrainEditorDisplayUpdate>>
    Build(FrameArena& arena, RenderSceneConnection& connection,
          Span<const uint32> addedComponents) noexcept;

    // Build로 만든 packet의 결과다. 거부됐으면 다음 Build가 다시 싣는다.
    void Commit(bool accepted, RenderSceneConnection& connection) noexcept;

    // 모든 표시를 버리고 머티리얼을 놓는다(연결을 뗄 때).
    void Clear(RenderSceneConnection& connection) noexcept;

    // 보낼 표시가 남은 component 수다(시험·진단).
    usize PendingCount() const noexcept;

private:
    // 머티리얼 사용자를 잡은 표시 하나다.
    struct Materials {
        explicit Materials(Allocator& allocator) noexcept
            : base(allocator), baseIds(allocator), overlays(allocator), overlayIds(allocator) {
        }

        Array<SceneMaterialRef> base;
        Array<render::RenderMaterialId> baseIds;
        Array<SceneTerrainOverlay> overlays;
        Array<render::RenderMaterialId> overlayIds;
    };

    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : next(allocator), sent(allocator) {
        }

        SlotHandle component;
        // 보낼 표시다(dirty일 때만 뜻이 있다).
        Materials next;
        // 렌더러가 가진 표시다.
        Materials sent;
        bool dirty = false;
        bool ready = false;
        bool inFlight = false;
    };

    static Result<void> UseAll(Materials& materials, RenderSceneConnection& connection) noexcept;
    static void ReleaseAll(Materials& materials, RenderSceneConnection& connection) noexcept;
    static void ReleaseBase(Materials& materials, RenderSceneConnection& connection) noexcept;

    Allocator& allocator_;
    // 키는 component slot의 index다.
    HashMap<uint32, UniquePtr<Entry>> entries_;
};

} // namespace rocks
