#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderPolyteReport.h>
#include <Renderer/PolyteOverrideRules.h>
#include <Renderer/PolytePageStreaming.h>
#include <Renderer/PolyteSectionTable.h>
#include <Renderer/PolyteSettings.h>

namespace rocks::render {

class RenderMaterialTable;
class RenderMeshTable;
class RenderScene;

// 렌더러의 Polyte 상태다(Docs/Design/Polyte 4.1절): 메시의 page 스트리밍을 갖고, 장치와 설정이
// 허락하고 Polyte 메시가 있을 때만 켠다. Renderer가 하나를 갖는다.
//
// 사용 예(Renderer::ApplyFrame):
//   polyte.TrackMesh(index, *desc.polyte);      // 메시 추가
//   polyte.Update(frame);                       // GPU Scene 갱신 앞
//   polyte.UpdateSections(scene, meshes, materials);
//   polyte.UntrackMesh(index);                  // 메시 제거
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RendererPolyte {
public:
    explicit RendererPolyte(Allocator& allocator) noexcept;
    RendererPolyte(const RendererPolyte&) = delete;
    RendererPolyte& operator=(const RendererPolyte&) = delete;

    // settings의 streamingQuality는 쓰지 않는다(여기서 정한다).
    void SetSettings(const PolyteSettings& settings) noexcept;
    // 프레임마다 불러도 된다. 값이 바뀌었을 때만 page 칸 수를 다시 정한다.
    void SetCaps(const PolyteCaps& caps) noexcept;

    const PolyteSettings& Settings() const noexcept {
        return settings_;
    }

    // PolytePageStreaming::Track·Untrack·RowOf와, 그 행의 AttachmentsOf다. 켜져 있지 않아도
    // 메시마다 부른다.
    Result<void> TrackMesh(uint32 meshIndex, const RenderMeshPolyteDesc& desc) noexcept {
        return streaming_.Track(meshIndex, desc);
    }

    void UntrackMesh(uint32 meshIndex) noexcept {
        streaming_.Untrack(meshIndex);
    }

    uint32 RowOf(uint32 meshIndex) const noexcept {
        return streaming_.RowOf(meshIndex);
    }

    uint32 AttachmentsOf(uint32 meshIndex) const noexcept {
        return streaming_.AttachmentsOf(streaming_.RowOf(meshIndex));
    }

    // 켤지 정하고, 켜져 있으면 스트리밍을 한 번 갱신한다. 한 렌더러 프레임에 장면이 여럿이면 첫
    // 호출만 갱신한다: 뒤 장면에서 더한 메시는 다음 프레임부터 Polyte로 그린다. 오류: 할당 실패.
    Result<void> Update(uint64 frame) noexcept;

    // 장면의 섹션 상태 표를 만들거나 갱신하고, 성공하면 장면의 바뀐 행 목록을 비운다. 켜져 있지
    // 않아도 부른다. 오류: 할당 실패(목록은 남는다).
    Result<void> UpdateSections(RenderScene& scene, const RenderMeshTable& meshes,
                                const RenderMaterialTable& materials) noexcept;

    // 장면의 표다(UpdateSections를 부른 적이 없으면 nullptr).
    PolyteSectionTable* FindSections(RenderSceneId scene) noexcept;
    const PolyteSectionTable* FindSections(RenderSceneId scene) const noexcept;

    void RemoveScene(RenderSceneId scene) noexcept;

    // GPU 쪽이 후보를 그리지 못했다. Error를 한 번 내고, 다음 Update부터 MarkAvailable까지 꺼 둔다
    // (대체 메시로 그린다 — PYD24).
    void MarkUnavailable(const char* reason) noexcept;

    // GPU 쪽이 셰이더와 파이프라인을 다시 열었다. 다음 Update부터 다시 켤 수 있다.
    void MarkAvailable() noexcept {
        unavailable_ = false;
    }

    // MarkUnavailable 뒤로 아직 MarkAvailable을 부르지 않았는가다.
    bool IsUnavailable() const noexcept {
        return unavailable_;
    }

    // 지금 스킨 메시를 Polyte로 그릴 수 있는가다(8.1.1절). Polyte 메시가 없어도 답한다. view의
    // 조건은 보지 않는다.
    RenderPolyteUse Use() const noexcept;

    // 장면이 Polyte 대체 머티리얼을 쓰는 규칙이다(Docs/Design/Polyte 12.3.3절). Polyte 메시가
    // 없어도 답한다.
    PolyteOverrideRules OverrideRules() const noexcept;

    // page 버퍼가 가질 수 있는 칸 수다(장치 상한).
    uint32 PageSlotLimit() const noexcept;

    // 설정과 장치가 Polyte를 그릴 수 있게 하는가다. Polyte가 있는 메시가 아직 없어도 참이다.
    bool IsUsable() const noexcept {
        return settings_.enabled && caps_.supported && caps_.deferredShaders && !unavailable_;
    }

    // 켜져 있는가다. 거짓이면 GPU 쪽이 자원을 놓는다.
    bool IsActive() const noexcept {
        return active_;
    }

    PolytePageStreaming& Streaming() noexcept {
        return streaming_;
    }

    const PolytePageStreaming& Streaming() const noexcept {
        return streaming_;
    }

private:
    struct SceneSections {
        SceneSections(Allocator& allocator, RenderSceneId id) noexcept
            : scene(id), table(allocator) {
        }

        RenderSceneId scene;
        PolyteSectionTable table;
    };

    void ApplyCapacity() noexcept;
    // 장치와 셰이더가 Polyte를 그릴 수 있다. 설정과 열기의 실패는 보지 않는다.
    bool HasDeviceSupport() const noexcept {
        return caps_.supported && caps_.deferredShaders;
    }

    PolyteSettings settings_;
    PolyteCaps caps_;
    PolytePageStreaming streaming_;
    Allocator* allocator_;
    Array<UniquePtr<SceneSections>> sections_;
    uint64 updatedFrame_ = NumericLimits<uint64>::Max();
    bool active_ = false;
    bool unsupportedReported_ = false;
    bool unavailable_ = false;
};

} // namespace rocks::render
