#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <RenderData/RenderIds.h>
#include <RenderData/SceneChangeList.h>
#include <World/World.h>

namespace rocks {

class RenderSceneConnection;

// 렌더 프리미티브 id다(월드 안 — 컴포넌트가 Render 상태로 갖는다).
struct RenderPrimitiveId {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }
};

// 월드의 렌더 장면이다(Docs/Design/Renderer 23.7절 RS0b4b — UE FScene의 게임 쪽 짝). Render 상태를
// 가진 정적 메시 컴포넌트가 프리미티브로 들어오고, 연결(RenderSceneConnection)이 프레임마다 쌓인
// 변경을 packet으로 만든다.
//
// - 프리미티브는 메시 기술이 있고 모든 section 머티리얼이 정해지면(Ready 또는 null — 실패는 null로
//   바꾸고 Warning) 인스턴스로 추가한다. 그 전에는 대기다(UE와 달리 머티리얼 로딩 중에는 그리지
//   않는다 — 23.7절 결정). 대기가 RenderSceneLongWaitFrames를 넘으면 한 번 Info다.
// - 변환은 표지만 세우고 packet을 만들 때 컴포넌트의 최종 월드 행렬을 읽는다(한 프레임 여러 이동은
//   항목 하나).
// - 연결이 없으면(엔진에 RenderSceneEngineSubsystem 연결이 없음) 모든 호출이 무동작이다.
//
// 사용 예(컴포넌트 Render 상태):
//   auto* scene = GetWorld().GetSubsystem<RenderSceneSubsystem>();
//   auto added = scene->AddPrimitive(Handle());          // CreateSystemState(Render)
//   scene->MarkTransformDirty(primitive);                 // OnTransformUpdated
//   scene->RemovePrimitive(primitive);                    // DestroySystemState(Render)
//
// 스레드: 게임 lane 전용이다.
class ROCKS_WORLDINTEGRATION_API RenderSceneSubsystem final : public WorldSubsystem {
public:
    explicit RenderSceneSubsystem(Allocator& allocator) noexcept;
    ~RenderSceneSubsystem() noexcept override;

    static WorldSubsystemType Type() noexcept;

    Result<void> Initialize(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;

    // 연결을 직접 붙인다(엔진 서브시스템 없이 — 시험·도구). 붙어 있으면 옛 연결에서 뗀다. null이면
    // 뗀다.
    Result<void> AttachConnection(RenderSceneConnection* connection) noexcept;

    // --- 컴포넌트 ---
    // component(StaticMeshComponent)를 대기 프리미티브로 넣는다. 연결이 없으면 null id다. 오류:
    // 할당 실패.
    Result<RenderPrimitiveId> AddPrimitive(ObjectHandle component) noexcept;
    // 프리미티브를 뺀다(추가를 보냈으면 인스턴스 제거를 쌓는다). 모르는 id는 무동작이다.
    void RemovePrimitive(RenderPrimitiveId primitive) noexcept;
    // 변환 표지를 세운다(아직 추가 전이면 무동작 — 추가 때 최종 변환을 읽는다).
    void MarkTransformDirty(RenderPrimitiveId primitive) noexcept;

    // --- 연결(RenderSceneConnection이 부른다) ---
    // 대기 프리미티브를 다시 본다(메시·머티리얼 준비). 오류: 할당 실패.
    Result<void> Prepare() noexcept;
    // 쌓인 인스턴스 변경(추가·변환·제거)을 arena에 담아 out에 쓴다(전역 메시·머티리얼은 연결 몫).
    Result<void> BuildChanges(FrameArena& arena, render::SceneChangeList& out) noexcept;
    // 마지막 BuildChanges가 받아들여졌는지다(참이면 실은 변경을 지운다).
    void Commit(bool accepted) noexcept;

    render::RenderSceneId SceneId() const noexcept {
        return scene_;
    }

    World* GetWorldOrNull() const noexcept {
        return world_;
    }

    // 엔진 기본 머티리얼을 이 장면 packet에 실었는가(받아들여짐)다.
    bool EngineDefaultSent() const noexcept {
        return defaultSent_;
    }

    void SetEngineDefaultInFlight(bool inFlight) noexcept {
        defaultInFlight_ = inFlight;
    }

    uint32 LivePrimitives() const noexcept;
    uint32 PendingPrimitives() const noexcept;

private:
    enum class PrimitiveState : uint8 {
        Free,
        Pending,
        Live
    };

    struct Primitive {
        explicit Primitive(Allocator& allocator) noexcept
            : materials(allocator), materialIds(allocator) {
        }

        PrimitiveState state = PrimitiveState::Free;
        uint32 generation = 0;
        ObjectHandle component{};
        AssetId mesh{};
        bool meshUsed = false;
        render::RenderMeshId meshId;
        // section 순 머티리얼 에셋과 렌더 id다(정해지면 채운다).
        bool materialsUsed = false;
        Array<AssetId> materials;
        Array<render::RenderMaterialId> materialIds;
        render::RenderInstanceId instance;
        bool addSent = false;
        bool addInFlight = false;
        bool transformDirty = false;
        bool transformInFlight = false;
        uint32 waitFrames = 0;
        bool waitReported = false;
    };

    Primitive* Find(RenderPrimitiveId primitive) noexcept;
    void PreparePrimitive(Primitive& primitive) noexcept;
    void ReleaseUses(Primitive& primitive) noexcept;
    Result<render::RenderInstanceId> AllocateInstance() noexcept;

    Allocator& allocator_;
    World* world_ = nullptr;
    RenderSceneConnection* connection_ = nullptr;
    render::RenderSceneId scene_{};
    Array<Primitive> primitives_;
    Array<uint32> freePrimitives_;
    Array<uint32> instanceGenerations_;
    Array<uint32> freeInstances_;
    Array<render::RenderInstanceId> removes_;
    usize removesInFlight_ = 0;
    bool defaultSent_ = false;
    bool defaultInFlight_ = false;
};

// 늦게 붙은 연결이 액터마다 다시 보는 컴포넌트 수 상한이다(넘으면 Warning).
inline constexpr usize RenderSceneRescanComponents = 64;

// 대기 프리미티브를 보고하는 프레임 수다(23.7절 — 한 번 Info).
inline constexpr uint32 RenderSceneLongWaitFrames = 300;

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::RenderSceneSubsystem, ROCKS_WORLDINTEGRATION_API)
