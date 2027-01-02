#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/DrawDistance.h>
#include <Renderer/DrawItemKey.h>
#include <Renderer/IdleMovableShadows.h>
#include <Renderer/PolyteOverrideRules.h>
#include <Renderer/RenderClothSlot.h>
#include <Renderer/RenderLightTable.h>
#include <Renderer/ReflectionCaptureTable.h>
#include <Renderer/RenderDecalTable.h>
#include <Renderer/RenderHeterogeneousVolumeTable.h>
#include <Renderer/RenderInstanceGroup.h>
#include <Renderer/RenderLocalFogVolumeTable.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/RenderLightmapTexelTable.h>
#include <Renderer/RenderVolumeLightmapTable.h>
#include <Renderer/RenderTerrainVirtualTextures.h>
#include <Renderer/RenderVirtualTextureVolumeTable.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/VirtualTexturePreloadRequest.h>
#include <Renderer/RenderMeshPrepareRequest.h>
#include <Renderer/RowCustomPrimitiveData.h>
#include <Renderer/SceneParameterCollections.h>
#include <Renderer/SceneInstanceLods.h>
#include <Renderer/VirtualTexturePrimitives.h>

// 렌더러 장면이다(Docs/Design/Renderer 22.3절, 4.2절). 렌더 lane 소유 SoA 테이블이고 행 =
// RenderInstanceId.slot.index다(빈 행은 살아 있지 않음). 장면 id마다 하나다(결정 RA2).
//
// 적용(ApplyInstanceChanges)은 23.4절 순서의 인스턴스 부분이다: 제거 → 추가 → 변환 갱신 → bounds
// 갱신 → pose → 천 → 플래그 갱신 → 섹션 상태(49.10절) → 머티리얼 배정, 각 목록은 순서대로.
// 메시·머티리얼 추가·제거는 렌더러가 앞뒤에서 테이블에 한다. 계약 위반(없는 id·다른 generation,
// 살아 있는 index의 추가, 없는 메시, 유한하지 않은 행렬, 잘못된 kind, section 머티리얼 수가 메시
// section 수와 다름, 살아 있지 않은 머티리얼, 범위 밖 section)은 그 명령만 무시하고 Log Error다.
//
// section 판정(23.4절): section마다 Draw(머티리얼 판정 Draw)·Skip(머티리얼 없음·머티리얼 Skip)·
// Wait(머티리얼 Wait)다. Draw가 아닌 section은 모든 pass에서 빠진다. 상태가 바뀔 때 Warning(Skip)·
// Info(Wait) 한 번이다.
//
// 이전 변환(22.3절 리뷰 B1): 변환 갱신을 받은 행은 이전 = 그 프레임 시작의 현재, 현재 = 새 값이고
// 이번 프레임 이동 목록에 들어간다(같은 프레임 갱신이 둘이면 뒤가 이기고 이전은 프레임 시작 값).
// 다음 프레임 적용 끝에 직전 이동 목록의 행 가운데 이번에 갱신이 없는 행은 이전 = 현재로 바꾸고
// 변경 행이 된다(GPU 항목을 다시 올린다). 추가된 행과 teleport는 이전 = 현재다.
//
// 결정성: 변경 행·제거 행 목록은 행 번호 오름차순이다. 같은 packet 열이면 같은 테이블·목록이다.
//
// 스레드: 렌더 lane 전용이다(동기화 없음).
namespace rocks::render {

class RenderLightmapAtlasTable;
class RenderMeshTable;
struct RenderMesh;
struct SectionMaterialSummary;

// skin 헤더 자리가 없는 행의 값이다.
inline constexpr uint32 NoSkinSlot = NumericLimits<uint32>::Max();

// 장면 capture sky light(실시간이 아닌 CapturedScene — Docs/Design/Renderer 30.3절 RS7b5c2)를
// 마지막으로 찍게 한 값이다. Renderer가 다시 찍을지 정하는 데 쓴다(captured가 거짓이면 다음 준비된
// 프레임에 찍는다).
struct SkySceneCaptureState {
    bool captured = false;
    // 찍은 그림을 쓴 적이 있다. 그림이 모자라 다시 찍는 동안에도 참이다(captured는 거짓이다).
    bool shown = false;
    RenderSkyLightDesc desc;
    uint32 resolution = 0;
    // 실시간 capture가 하늘 메시를 찍은 뒤 지난 프레임 수다(53.2절 FU2 — 시간 분할 주기).
    uint32 framesSinceCapture = 0;
    // 장면 준비 전이라 찍기를 미뤘음(Info)과 문턱을 근평면으로 올렸음(Warning)을
    // 알렸는가다(장면마다 한 번 — 미루기가 끝나거나 문턱이 다시 커지면 지운다).
    bool deferredReported = false;
    bool nearClampReported = false;
};

// 인스턴스의 머티리얼 구성이 Polyte로 그릴 수 있는가다(Docs/Design/Polyte 1.3절 5).
enum class PolyteMaterials : uint8 {
    // 반투명·물·하늘 머티리얼이 있거나 아직 정하지 못한 section이 있다. 대체 메시로 그린다.
    Unsupported,
    Opaque,
    // Masked 머티리얼이 있다. render.polyte.allow_masked가 꺼지면 대체 메시로 그린다.
    Masked
};

class ROCKS_RENDERER_API RenderScene {
public:
    RenderScene(Allocator& allocator, RenderSceneId id) noexcept;

    // section 하나의 판정이다.
    // section 머티리얼 자신의 판정·원인과 무엇으로 그리는가다(23.6절).
    struct SectionState {
        RenderMaterialVerdict verdict = RenderMaterialVerdict::Skip;
        RenderMaterialReason reason = RenderMaterialReason::NoMaterial;
        SectionMaterialChoice choice = SectionMaterialChoice::Wait;
        // RenderSectionStateFlag bit와 메시가 정한 bit(SectionMeshMask)다(49.10절 SP-RN2d).
        // 그리지 않는 동안 위 셋은 마지막 값에 머문다(다시 보일 때 같은 로그를 되풀이하지 않는다).
        uint8 flags = 0;

        bool IsDrawn() const noexcept {
            return (flags & (RenderSectionHidden | SectionDisabledByMesh)) == 0;
        }

        // 물체가 그림자를 드리울 때 이 섹션도 드리우는가다.
        bool CastsShadow() const noexcept {
            return (flags & SectionCastsNoShadow) == 0;
        }

        // 광선 추적 장면에 있는가다.
        bool IsInRayScene() const noexcept {
            return IsDrawn() && (flags & SectionHiddenFromRays) == 0;
        }
    };
    // 메시가 끈 섹션이다(RenderMeshSection::disabled — 인스턴스 추가 때 정해지고 갱신이 지우지
    // 않는다).
    static constexpr uint8 SectionDisabledByMesh = 1u << 7;
    // 메시가 그림자를 끈 섹션이다(RenderMeshSection::castShadow가 거짓 — 26.5절). 위와 같이
    // 인스턴스 갱신이 지우지 않는다.
    static constexpr uint8 SectionCastsNoShadow = 1u << 6;
    // 메시가 광선 추적에서 뺀 섹션이다(RenderMeshSection::visibleInRayTracing이 거짓).
    static constexpr uint8 SectionHiddenFromRays = 1u << 5;
    static constexpr uint8 SectionMeshMask =
        SectionDisabledByMesh | SectionCastsNoShadow | SectionHiddenFromRays;
    static_assert((RenderSectionStateMask & SectionMeshMask) == 0);

    RenderScene(const RenderScene&) = delete;
    RenderScene& operator=(const RenderScene&) = delete;

    RenderSceneId Id() const noexcept {
        return id_;
    }

    // changes를 적용할 행·목록 용량을 확보한다(렌더러가 메시 추가 전에 불러 packet 전체를
    // 원자적으로 만든다 — 확보만 하고 적용하지 않는다). RenderIdIndexLimit를 넘는 index는 세지
    // 않는다. 오류: 할당 실패(늘어난 빈 행만 남는다).
    Result<void> Reserve(const SceneChangeList& changes) noexcept;

    // 인스턴스 명령을 적용한다(frame은 렌더러 프레임 번호 — 1부터, 적용마다 커진다). 변경 행·제거
    // 행 목록을 이번 프레임 것으로 바꾼다. 머티리얼 배정은 그리기 항목만 다시 만들고, 최대 WPO
    // 변위가 바뀔 때만 변경 행이 된다(53.5절). 오류: InvalidArgument(frame이 지난 적용 번호 이하 —
    // 0 포함), 할당 실패(적용 전에 용량을 확보하므로 장면은 그대로다).
    Result<void> ApplyInstanceChanges(const SceneChangeList& changes, RenderMeshTable& meshes,
                                      RenderMaterialTable& materials, uint64 frame) noexcept;

    // materials.Changed()와 바뀐 컬렉션 값을 쓰는 살아 있는 행에 그 변화를 옮긴다(렌더러가 부른다
    // — 45.2.11절 TNR1c0). 구조가 바뀐 머티리얼을 쓰면 section 판정·그리기 항목을 다시 만들고
    // MaterialRevision을 올린다. 그림자 깊이에 닿는 값만 바뀌었으면 MaterialRevision만 올린다. 판정
    // 문맥이 바뀌었으면 모든 행을 다시 만든다. 켜진 WPO나 최대 WPO 변위가 바뀐 행은 변경 행이
    // 된다(53.5절). applying은 지금 적용하는 장면인가다. 참이면 이번 변경 행 목록에, 거짓이면(같은
    // 프레임에 먼저 적용을 끝낸 장면도) 다음 적용의 목록에 넣는다.
    void ApplyMaterialChanges(const RenderMaterialTable& materials, bool applying) noexcept;

    // 라이트맵 atlas 테이블이다(30.6.3절 — 렌더러가 장면을 만들 때 준다, 장면보다 오래 산다).
    // 없으면 라이트맵을 가진 인스턴스 추가는 계약 위반이다.
    void SetLightmapAtlases(RenderLightmapAtlasTable* atlases) noexcept {
        lightmapAtlases_ = atlases;
    }

    // 그리기 거리와 WPO 끄기 거리의 배율이다(render.view_distance_scale — 53.5절). 바뀌면 다음
    // 적용이 끄기 거리가 있는 행과 거리로 자르는 묶음을 변경 행으로 둔다(GPU Scene 항목과 묶음 값이
    // 배율을 곱한 값이다).
    void SetViewDistanceScale(double scale) noexcept {
        viewDistanceScaleChanged_ = viewDistanceScaleChanged_ || viewDistanceScale_ != scale;
        viewDistanceScale_ = scale;
    }

    // Polyte 대체 머티리얼을 쓰는 규칙이다(Docs/Design/Polyte 12.3.3절). 바뀌면 이어지는
    // ApplyMaterialChanges가 대체 목록이 있는 행만 다시 만든다. 처음에는 쓰지 않는다.
    void SetPolyteOverrideRules(const PolyteOverrideRules& rules) noexcept {
        polyteOverrideRulesChanged_ =
            polyteOverrideRulesChanged_ || !(polyteOverrideRules_ == rules);
        polyteOverrideRules_ = rules;
    }

    // 모든 인스턴스를 지운다(메시·머티리얼 사용자 수를 내린다 — 장면을 버리기 전에 부른다). 제거 행
    // 목록은 지운 행이다.
    void Clear(RenderMeshTable& meshes, RenderMaterialTable& materials) noexcept;

    // 행 수(가장 큰 index + 1)와 살아 있는 인스턴스 수다.
    uint32 RowCount() const noexcept {
        return static_cast<uint32>(alive_.Size());
    }

    uint32 LiveCount() const noexcept {
        return liveCount_;
    }

    bool IsAlive(RenderInstanceId id) const noexcept;

    bool IsRowAlive(uint32 row) const noexcept {
        return row < alive_.Size() && alive_[row];
    }

    // 행의 지금 인스턴스 id generation이다(row < RowCount() — 편집 picking 결과 id, 49.4절).
    uint32 Generation(uint32 row) const noexcept {
        return generation_[row];
    }

    // 행 칸이다(row < RowCount() 전제 — 죽은 행은 마지막 값이 남는다).
    // 인스턴스 종류다(38.5a절 RS12a).
    RenderInstanceKind Kind(uint32 row) const noexcept {
        return kind_[row];
    }

    // skin 레코드 머리의 자리다(SkinRecords.h). skinned 행은 추가할 때 받아 지울 때까지 바꾸지
    // 않고, 다른 행은 NoSkinSlot이다. GPU Scene 항목이 이 번호를 담는다.
    uint32 SkinSlot(uint32 row) const noexcept {
        return skinSlot_[row];
    }

    // 지금까지 쓴 자리의 수다. 자리 번호는 이보다 작고, 빈 자리가 섞일 수 있다.
    uint32 SkinSlotCount() const noexcept {
        return skinSlotCount_;
    }

    // 묶음을 고칠 때 상자 계산을 나눠 할 scheduler다(없으면 호출 스레드가 모두 한다). 장면보다 오래
    // 살아야 한다.
    void SetScheduler(WorkerScheduler* scheduler) noexcept {
        scheduler_ = scheduler;
    }

    // 살아 있는 InstancedStaticMesh 행의 묶음 자료다(55.3절). 다른 종류의 행이면 nullptr이다.
    const RenderInstanceGroup* InstanceGroup(uint32 row) const noexcept {
        return alive_[row] && kind_[row] == RenderInstanceKind::InstancedStaticMesh
                   ? groups_[row].Get()
                   : nullptr;
    }

    // 살아 있는 SplineMesh 행의 곡선이다(56장). 다른 종류의 행이면 nullptr이다.
    const RenderSplineMeshDesc* SplineMesh(uint32 row) const noexcept {
        return IsSplineMesh(row) ? &splines_[row]->current : nullptr;
    }

    // 이전 프레임의 곡선이다. 이번 프레임에 갱신이 없었으면 지금 곡선과 같다.
    const RenderSplineMeshDesc* PreviousSplineMesh(uint32 row) const noexcept {
        return IsSplineMesh(row) ? &splines_[row]->previous : nullptr;
    }

    // 이번 프레임에 곡선이 바뀐 스플라인 메시인가다.
    bool IsSplineMeshMoving(uint32 row) const noexcept {
        return IsSplineMesh(row) && !(splines_[row]->previous == splines_[row]->current);
    }

    // 살아 있는 행의 custom primitive data다(58장). 지금 값과 이전 값이 모두 없으면 nullptr이다.
    const RowCustomPrimitiveData* CustomPrimitiveData(uint32 row) const noexcept {
        const RowCustomPrimitiveData* data =
            alive_[row] ? customPrimitiveData_[row].Get() : nullptr;
        return data != nullptr && !data->IsEmpty() ? data : nullptr;
    }

    // 그 값의 해시다. 값이 없으면 0이다.
    uint64 CustomPrimitiveDataHash(uint32 row) const noexcept {
        const RowCustomPrimitiveData* data = CustomPrimitiveData(row);
        return data != nullptr ? data->Hash() : 0;
    }

    // 그릴 인스턴스가 있는 살아 있는 행인가다. 인스턴스가 없는 묶음만 거짓이다(상자도 없다).
    bool HasInstances(uint32 row) const noexcept {
        const RenderInstanceGroup* group = InstanceGroup(row);
        return group == nullptr || group->LiveCount() != 0;
    }

    // skinned 인스턴스의 현재·이전 pose다(메시 bone map 순 — 38.5a절 RS12a). pose가 한 번도 오지
    // 않았으면 비었다(렌더러가 단위 행렬로 그린다). frame에 pose 갱신이 없었으면 이전 = 현재다.
    Span<const RenderSkinBone> SkinBones(uint32 row) const noexcept {
        return skins_[row].current.View();
    }

    Span<const RenderSkinBone> PreviousSkinBones(uint32 row, uint64 frame) const noexcept {
        const RowSkin& skin = skins_[row];
        return skin.poseFrame == frame ? skin.previous.View() : skin.current.View();
    }

    // skinned 행의 현재·이전 morph 가중치다(메시 morph 순 — 38.5c절 RS12c). 규칙은 본과 같다(pose가
    // 한 번도 오지 않았으면 비었다 — 모두 0으로 본다).
    Span<const float> SkinMorphWeights(uint32 row) const noexcept {
        return skins_[row].currentWeights.View();
    }

    Span<const float> PreviousSkinMorphWeights(uint32 row, uint64 frame) const noexcept {
        const RowSkin& skin = skins_[row];
        return skin.poseFrame == frame ? skin.previousWeights.View() : skin.currentWeights.View();
    }

    // skinned 행의 pose가 이번 프레임(LastFrame)에 바뀌었는가다(38.5b절 RS12b — 이전 본·morph
    // 가중치와 현재가 한 값이라도 다름, 38.5c절 — 천 결과 하나라도 움직임, 38.5e절). 첫 pose·
    // teleport·pose 없는 프레임은 거짓이다. 정적 행은 거짓이다.
    bool IsSkinMoving(uint32 row) const noexcept;

    // skinned 행의 천 결과다(38.5e절 RS12e — 마지막 천 갱신의 자료 순). 갱신이 한 번도 오지
    // 않았거나 빈 갱신으로 껐으면 0개다(천 섹션은 skin만으로 그린다).
    uint32 ClothSlotCount(uint32 row) const noexcept {
        return static_cast<uint32>(cloths_[row].current.Size());
    }

    // dataIndex의 천 결과 번호다(없으면 RenderNoClothSlot).
    uint32 FindClothSlot(uint32 row, uint32 dataIndex) const noexcept;

    // 천 결과 slot번(< ClothSlotCount)의 현재 값이다.
    RenderClothSlot ClothSlot(uint32 row, uint32 slot) const noexcept;

    // 천 결과 slot번의 이전 값이다. frame에 천 갱신이 없었으면 현재와 같다. 그 갱신에서 처음
    // 받은(또는 정점 수가 바뀐) dataIndex·teleport도 현재와 같다.
    RenderClothSlot PreviousClothSlot(uint32 row, uint32 slot, uint64 frame) const noexcept;

    // 천 결과 slot번의 이전과 현재가 다른가다(frame에 천 갱신이 있었고 위치·법선·행렬 중 한
    // 값이라도 다름).
    bool IsClothSlotMoving(uint32 row, uint32 slot, uint64 frame) const noexcept;

    // 마지막 천 갱신의 섞기 무게와 world scale이다(갱신이 없으면 1·(1, 1, 1)).
    float ClothBlendWeight(uint32 row) const noexcept {
        return cloths_[row].blendWeight;
    }

    const Vec3& ClothWorldScale(uint32 row) const noexcept {
        return cloths_[row].worldScale;
    }

    // Particles 행은 null이다.
    RenderMeshId Mesh(uint32 row) const noexcept {
        return mesh_[row];
    }

    // 카드 캡처와 voxel화가 그릴 메시다(RenderInstanceIndirectMesh — 53.14.7절). 따로 받지 않았거나
    // 그리는 메시가 Polyte이면 Mesh(row)다.
    RenderMeshId IndirectMesh(uint32 row) const noexcept {
        return UsesIndirectMesh(row) ? indirectRows_[row]->mesh : mesh_[row];
    }

    // 인스턴스의 local bounds다(메시 행은 메시 bounds, Particles와 SplineMesh 행은 호출자가 준 값
    // — 53.13절, 56.2절).
    const RenderLocalBounds& LocalBounds(uint32 row) const noexcept {
        return localBounds_[row];
    }

    // 투명 정렬의 우선순위와 거리 덧셈 값(cm)이다(RenderInstanceDesc — 53.13절 5.2).
    int32 TranslucencySortPriority(uint32 row) const noexcept {
        return sortPriority_[row];
    }

    float TranslucencySortDistanceOffset(uint32 row) const noexcept {
        return sortDistanceOffset_[row];
    }

    const Mat4d& LocalToWorld(uint32 row) const noexcept {
        return localToWorld_[row];
    }

    const Mat4d& PreviousLocalToWorld(uint32 row) const noexcept {
        return previousLocalToWorld_[row];
    }

    const Vec3d& ActorWorldPosition(uint32 row) const noexcept {
        return actorWorldPosition_[row];
    }

    // RenderInstanceFlagBits다. 런타임 가상 텍스처 때문에 주 pass에서 빠진 행은 게임이 숨긴 행처럼
    // Visible이 꺼져 있다(UpdateVirtualTexturePrimitives). 그림자를 드리우는 섹션이 하나도 없는
    // 행은 그림자의 bit가 꺼져 있다(26.5절).
    uint32 Flags(uint32 row) const noexcept {
        return flags_[row] & ~hiddenFlags_[row];
    }

    // 편집 Wireframe 색(sRGB 8bit — 42.5c절 RN6c)이다.
    Color WireframeColor(uint32 row) const noexcept {
        return wireframeColor_[row];
    }

    // custom depth 값(51.9.5절 PP6b)이다.
    const RenderCustomDepthDesc& CustomDepth(uint32 row) const noexcept {
        return customDepth_[row];
    }

    // 구운 정적 조명 값(30.6.3절 RS7e1)이다.
    const RenderStaticLightingDesc& StaticLighting(uint32 row) const noexcept {
        return staticLighting_[row];
    }

    // 굽기 전 라이트맵 해상도다(Ignis 14.19.3절). 라이트맵을 가진 행에서는 쓰지 않는다.
    const RenderUnbuiltLightmapDesc& UnbuiltLightmap(uint32 row) const noexcept {
        return unbuiltLightmap_[row];
    }

    // 구운 조명이나 굽기 전 해상도가 바뀐 마지막 프레임이다. GPU Scene이 라이트맵 행을 다시 올릴지
    // 이것으로 정한다.
    uint64 StaticLightingFrame(uint32 row) const noexcept {
        return staticLightingFrame_[row];
    }

    // 메시의 라이트맵 UV 채널이다(라이트맵을 받지 않으면 0).
    uint32 LightmapTexCoordIndex(uint32 row) const noexcept {
        return HasLightmap(row)                             ? staticLighting_[row].texCoordIndex
               : unbuiltLightmap_[row].innerResolution != 0 ? unbuiltLightmap_[row].texCoordIndex
                                                            : 0u;
    }

    // 라이트맵을 가진 행인가다.
    bool HasLightmap(uint32 row) const noexcept {
        return !staticLighting_[row].atlas.IsNull();
    }

    // 라이트맵을 가진 인스턴스가 하나라도 있는가다(View ViewFlagBakedLighting — 30.6.8절 RS7e3).
    bool HasLightmapInstances() const noexcept {
        return lightmapInstanceCount_ > 0;
    }

    // 그 행의 라이트맵 atlas다. 라이트맵을 가진 행에만 부른다.
    const RenderLightmapAtlasDesc& LightmapAtlasOf(uint32 row) const noexcept;

    const DrawDistanceRange& DrawDistance(uint32 row) const noexcept {
        return drawDistance_[row];
    }

    // 거리장 그림자를 드리우지 않는 자기 표면까지의 거리(cm — 37.5i절)다.
    float DistanceFieldSelfShadowBias(uint32 row) const noexcept {
        return distanceFieldSelfShadowBias_[row];
    }

    // 정점을 움직이는(WPO) 머티리얼이 켜져 있는가다(53.5절 — 끄기 거리는 view마다 셰이더가 본다).
    // Polyte 대체 머티리얼을 쓰는 행은 둘 가운데 하나라도 켜지면 참이다.
    bool WorldOffsetActive(uint32 row) const noexcept {
        return rows_[row].worldOffsetActive;
    }

    // 광선 장면이 보는 WPO다. 광선은 행의 메시를 원래 머티리얼로만 그린다(LOD 목록의
    // 다른 LOD와 Polyte 대체 머티리얼은 보지 않는다).
    bool RayWorldOffsetActive(uint32 row) const noexcept {
        return rows_[row].rayWorldOffsetActive;
    }

    // 켜진 WPO의 최대 변위(cm)다. WPO가 꺼져 있거나 제한이 없으면 0이다. Polyte 대체 머티리얼을
    // 쓰는 행은 둘 가운데 큰 값이다.
    float WorldOffsetExtent(uint32 row) const noexcept {
        return rows_[row].worldOffsetExtent;
    }

    // 켜진 WPO가 거리로 꺼지는가다. 끄는 거리가 없거나, "늘 평가" 머티리얼의 section이 하나라도
    // 있으면 거짓이다(UE AnyMaterialAlwaysEvaluatesWorldPositionOffset).
    bool WorldOffsetStopsByDistance(uint32 row) const noexcept {
        return rows_[row].worldOffsetActive && !rows_[row].worldOffsetAlways &&
               worldOffsetDisableDistance_[row] > 0.0;
    }

    // 행의 메시만 본 켜진 WPO와 그 최대 변위(cm)다. LOD 목록이 있는 묶음의 위 두 값은 모든 LOD를
    // 합친 것이다. 첫 LOD만 그리는 쪽(voxel, 거리장, Radia)이 쓴다(55.6절). 광선 장면은 대체
    // 머티리얼도 빼므로 RayWorldOffsetActive를 쓴다.
    bool FirstLodWorldOffsetActive(uint32 row) const noexcept {
        return rows_[row].firstLodWorldOffsetActive;
    }

    float FirstLodWorldOffsetExtent(uint32 row) const noexcept {
        return rows_[row].firstLodWorldOffsetExtent;
    }

    // 모든 pass에서 뒷면도 그리는가다(RenderInstanceDesc::drawBackFaces — 53.3절).
    bool DrawsBackFaces(uint32 row) const noexcept {
        return drawsBackFaces_[row];
    }

    // bounds에 더한 길이(cm)다: WPO의 최대 변위와 Polyte가 표면을 미는 가장 긴 거리의 합이다.
    float BoundsPad(uint32 row) const noexcept {
        return rows_[row].boundsPad;
    }

    // 인스턴스가 WPO를 평가하는가다(RenderInstanceDesc::evaluateWorldPositionOffset).
    bool EvaluatesWorldOffset(uint32 row) const noexcept {
        return evaluateWorldOffset_[row];
    }

    // 서 있어도 WPO velocity를 쓰는가다(켜진 WPO가 있고 desc가 끄지 않았다 — 53.5절).
    bool WorldOffsetWritesVelocity(uint32 row) const noexcept {
        return WorldOffsetActive(row) && worldOffsetWritesVelocity_[row];
    }

    // 화소 애니메이션 머티리얼(54.1절 5 — UE AnyMaterialHasPixelAnimation)이나 temporal 반응성을
    // 내는 불투명 머티리얼(54.6절)로 그리는 section이 있는가다. 서 있어도 velocity를 쓴다.
    bool HasPixelAnimation(uint32 row) const noexcept {
        return rows_[row].pixelAnimation;
    }

    // 물체가 가만히 있어도 화소의 모양이 달라지는가다: opacity mask나 pixel depth offset이 시간이나
    // 카메라를 읽는 머티리얼의 section이 하나라도 있다(MaterialShaderTraits::animatesPixelShape —
    // Docs/Design/VirtualShadows 9.7절). LOD 목록이 있는 묶음은 모든 LOD를 본다.
    bool AnimatesPixelShape(uint32 row) const noexcept {
        return rows_[row].animatesPixelShape;
    }

    // 머티리얼이 거리장에 넣을 수 있는 구성인가다(37.5b절 1 — UE StaticMeshSceneProxy):
    // 불투명·마스크 section이 하나 이상이고 하늘·Single Layer Water section이 없다. Polyte 대체
    // 머티리얼을 쓰는 행은 대체로 본다. 바뀌면 변경 행이 된다.
    bool HasDistanceFieldMaterials(uint32 row) const noexcept {
        return rows_[row].distanceField;
    }

    // 머티리얼 구성이 Polyte로 그릴 수 있는가다(Docs/Design/Polyte 1.3절 5). 대체 머티리얼이
    // 적용되는 행은 대체로 본다. 바뀌면 변경 행이 된다.
    PolyteMaterials PolyteMaterialsOf(uint32 row) const noexcept {
        return rows_[row].polyte;
    }

    // Polyte로 그릴 때 대체 머티리얼을 쓰는 행인가다(Docs/Design/Polyte 12.2절). view와 page의
    // 상태를 보지 않으므로, 장면에 하나뿐인 거리장, 카드, voxel의 머티리얼을 이것으로 정한다.
    // 바뀌면 변경 행이 된다.
    bool UsesPolyteOverride(uint32 row) const noexcept {
        return rows_[row].usesPolyteOverride;
    }

    // section 순 Polyte 대체 머티리얼이다. 비면 대체가 없고, null인 칸은 원래 머티리얼을 쓴다.
    Span<const RenderMaterialId> PolyteSectionMaterials(uint32 row) const noexcept {
        return polyteOverrides_[row] != nullptr ? polyteOverrides_[row]->materials.View()
                                                : Span<const RenderMaterialId>();
    }

    // 머티리얼을 기다리는(Wait) section이 있는가다.
    bool HasWaitingSections(uint32 row) const noexcept {
        return rows_[row].waiting != 0;
    }

    // 그리는 section의 머티리얼 배정·판정·렌더 상태를 다시 본 횟수다. 값이 바뀌었으면 그것으로 만든
    // 것(광선 장면의 섹션 자료)을 다시 만든다.
    uint64 MaterialStamp(uint32 row) const noexcept {
        return rows_[row].materialStamp;
    }

    // IndirectDrawItems로 찍은 표면이 달라졌을 수 있는 횟수다. 값이 바뀌었으면 찍어 둔 표면(Radia
    // surface cache — 37.5f절)을 다시 찍는다. 간접 메시가 있으면 그리는 메시를 바꿔도 그대로다.
    uint64 IndirectStamp(uint32 row) const noexcept {
        return rows_[row].indirectStamp;
    }

    // IndirectDrawItems에 머티리얼을 기다리는(Wait) section이 있는가다.
    bool HasWaitingIndirectSections(uint32 row) const noexcept {
        // 대체 머티리얼을 쓰는 행은 그 항목이 모두 준비되었다.
        return UsesIndirectMesh(row) ? indirectRows_[row]->waiting != 0
                                     : !UsesPolyteOverride(row) && HasWaitingSections(row);
    }

    // 그리기 거리와 WPO 끄기 거리의 배율이다(SetViewDistanceScale).
    double ViewDistanceScale() const noexcept {
        return viewDistanceScale_;
    }

    // WPO 끄기 거리 × 배율의 제곱(cm²)이다. 0이면 끄기 거리가 없다.
    double WorldOffsetDisableDistanceSquared(uint32 row) const noexcept;

    // world bounds다(메시 local bounds × localToWorld — Core TransformBoxSphereBounds, 켜진 WPO의
    // 최대 변위만큼 늘린 값 — 53.5절).
    const BoxSphereBounds<double>& WorldBounds(uint32 row) const noexcept {
        return worldBounds_[row];
    }

    // WPO 변위를 더하지 않은 world bounds다. 가상 텍스처의 페이지는 WPO를 그리지 않아 이것을 쓴다.
    const BoxSphereBounds<double>& MeshBounds(uint32 row) const noexcept {
        return meshBounds_[row];
    }

    // 단면 머티리얼로 그릴 때의 컬 방향이다. 거울상으로 시작하는 스플라인 메시는 한 번 더
    // 뒤집힌다(56.5절). 인스턴스 묶음은 자리마다의 부호를 따로 본다.
    graphics::CullMode ObjectCull(uint32 row) const noexcept;

    // localToWorld 행렬식이 음수인가.
    bool NegativeDeterminant(uint32 row) const noexcept {
        return negativeDeterminant_[row];
    }

    // 마지막으로 바뀐 프레임이다(GPU 항목을 다시 올릴 기준 — 22.7절).
    uint64 DirtyFrame(uint32 row) const noexcept {
        return dirtyFrame_[row];
    }

    // 그리는 모양(깊이)이 마지막으로 바뀐 프레임이다: 추가, 변환, bounds(정점이 바뀌었다는
    // 뜻이다), skin pose, 천, 플래그, section 머티리얼 배정, section 보이기 때 오른다. 직전 이동
    // 행의 이전 = 현재 맞춤(velocity만 바뀐다)에는 오르지 않는다. 그림자 캐시의 정적 시전 서명이
    // 쓴다(43.5c절 BW3a).
    uint64 ShapeFrame(uint32 row) const noexcept {
        return shapeFrame_[row];
    }

    // 가상 그림자가 보는 ShapeFrame이다(Docs/Design/VirtualShadows 13.3절). 행이 고른 캐시 방식이
    // 보지 않는 까닭이면 오르지 않는다: Rigid는 정점의 움직임, Static은 변환도 보지 않는다. Auto와
    // Always면 ShapeFrame과 같다.
    uint64 ShadowShapeFrame(uint32 row) const noexcept {
        return shadowShapeFrame_[row];
    }

    // 행이 고른 가상 그림자의 캐시 방식이다. 입자는 늘 Auto다.
    RenderShadowCacheBehavior ShadowCacheBehavior(uint32 row) const noexcept {
        return shadowCacheBehavior_[row];
    }

    // 행이 쓰는 머티리얼 때문에 그림자 깊이가 달라질 수 있을 때마다 오르는 번호다(45.2.11절 TNR1c0
    // — ApplyMaterialChanges). 행을 다시 써도 되돌아가지 않는다. ShapeFrame과 함께 그림자 캐시의
    // 정적 시전 서명이 쓴다.
    uint64 MaterialRevision(uint32 row) const noexcept {
        return materialRevision_[row];
    }

    // 행의 그리기 항목이다(Draw section마다 pass별 — section 순, 같은 section 안은 PositionDepth·
    // MaterialDepth·Velocity·MaterialVelocity·BasePass 순). LOD 목록이 있는 묶음도 행의 메시
    // 것만이다.
    Span<const DrawItemKey> DrawItems(uint32 row) const noexcept {
        return rows_[row].items.View();
    }

    // 행의 LOD 목록이다(55.6절, VirtualTexture 6.2.1절).
    const SceneInstanceLods& InstanceLods() const noexcept {
        return instanceLods_;
    }

    // 카메라마다 LOD를 고르는 묶음인가다(55.6절): 목록에 LOD가 둘 이상이고 첫 LOD가 행의 메시이며,
    // 묶음 값이 고르라고 하고, 편집 화면이 섹션을 숨기거나 외곽선에서 빼지 않았다. 거짓이면 모든
    // 인스턴스를 DrawItems로 그린다.
    bool SelectsInstanceLods(uint32 row) const noexcept;

    // 행이 그리기 항목을 가진 LOD의 수다. 목록이 없으면 1이다.
    uint32 DrawLodCount(uint32 row) const noexcept {
        return 1u + static_cast<uint32>(CoarserLods(row).Size());
    }

    // LOD 하나의 그리기 항목과 섹션 상태다. order는 목록의 순번(< DrawLodCount)이고, 0은
    // DrawItems와 SectionStates다. 카메라가 고른 LOD(InstanceLodSelection)만 이것으로 그린다.
    Span<const DrawItemKey> LodDrawItems(uint32 row, uint32 order) const noexcept {
        return order == 0 ? DrawItems(row) : CoarserLods(row)[order - 1].items.View();
    }

    Span<const SectionState> LodSectionStates(uint32 row, uint32 order) const noexcept {
        return order == 0 ? SectionStates(row) : CoarserLods(row)[order - 1].states.View();
    }

    // Polyte로 그릴 때의 항목이다(Docs/Design/Polyte 12.3절). 대체 머티리얼이 적용되면 대체로 만든
    // 깊이 항목과 BasePass 항목뿐이고, 아니면 DrawItems(row)다.
    Span<const DrawItemKey> PolyteDrawItems(uint32 row) const noexcept {
        return rows_[row].appliesPolyteOverride ? polyteOverrides_[row]->items.View()
                                                : rows_[row].items.View();
    }

    // 카드 캡처와 voxel화가 그릴 항목이다. 간접 메시를 쓰면 그 메시의 깊이 항목과 BasePass
    // 항목뿐이고(라이트맵 없음), Polyte 대체 머티리얼을 쓰면 PolyteDrawItems(row), 아니면
    // DrawItems(row)다.
    Span<const DrawItemKey> IndirectDrawItems(uint32 row) const noexcept {
        if (UsesIndirectMesh(row)) {
            return indirectRows_[row]->items.View();
        }

        return UsesPolyteOverride(row) ? PolyteDrawItems(row) : rows_[row].items.View();
    }

    // 변위 한도가 없는 WPO가 켜져 있는가다. bounds 밖으로 움직일 수 있어 bounds로 버리지 못한다.
    bool HasUnboundedWorldOffset(uint32 row) const noexcept {
        return rows_[row].worldOffsetActive && rows_[row].worldOffsetExtent <= 0.0f;
    }

    // 인스턴스가 고른 가림 판정 방식이다(27.10절).
    RenderOcclusionTest OcclusionTest(uint32 row) const noexcept {
        return occlusionTest_[row];
    }

    // HZB occlusion 판정에서 빼는가다(27.10절 — UE CanBeOccluded). Automatic이면 bounds를 믿을 수
    // 없거나 custom depth를 그리는 행을 뺀다.
    bool OcclusionExempt(uint32 row) const noexcept {
        const RenderOcclusionTest test = occlusionTest_[row];
        return test == RenderOcclusionTest::Never ||
               (test == RenderOcclusionTest::Automatic &&
                (HasUnboundedWorldOffset(row) || customDepth_[row].enabled));
    }

    // section 순 머티리얼과 판정이다.
    Span<const RenderMaterialId> SectionMaterials(uint32 row) const noexcept {
        return rows_[row].materials.View();
    }

    Span<const SectionState> SectionStates(uint32 row) const noexcept {
        return rows_[row].states.View();
    }

    // Particles 행 하나의 이번 프레임 그리기다(53.13절 FU13). items의 section은 입자 그리기 번호다.
    struct ParticleRowDraws {
        uint32 row = 0;
        Span<const DrawItemKey> items;
        // 켜진 WPO 머티리얼이 있는가와 최대 변위(cm, 0이면 제한 없음)다.
        bool worldOffsetActive = false;
        float worldOffsetExtent = 0.0f;
    };

    // Particles 행들의 이번 프레임 그리기를 바꾼다(ApplyInstanceChanges·RebuildRowsUsing 뒤, GPU
    // Scene 갱신 앞에 부른다). draws에 없는 입자 행은 항목이 비고 그리지 않는다. 행은 살아 있는
    // Particles 행이고 한 번씩만 나온다. 켜진 WPO나 변위가 바뀐 행은 변경 행이 된다. 오류: 할당
    // 실패.
    Result<void> SetParticleDraws(Span<const ParticleRowDraws> draws, uint64 frame) noexcept;

    // 지금 대체가 필요한데 기본 머티리얼이 없는 section 수다(23.6절 — 렌더러가 Fatal).
    uint64 MissingDefaultSections() const noexcept {
        return missingDefault_;
    }

    // 게임 lane이 마지막 packet에서 알린 적재 중 항목 수다(SceneChangeList::pendingLoads — 반사
    // capture는 0일 때만 찍는다, 30.3절 RS7b4).
    uint32 PendingLoads() const noexcept {
        return pendingLoads_;
    }

    void SetPendingLoads(uint32 count) noexcept {
        pendingLoads_ = count;
    }

    // 게임 lane이 마지막 packet에서 알린 SceneChangeList::texturesSettling이다. 참이면 처음 찍는
    // capture를 미룬다.
    bool TexturesSettling() const noexcept {
        return texturesSettling_;
    }

    void SetTexturesSettling(bool settling) noexcept {
        texturesSettling_ = settling;
    }

    // 지금 머티리얼을 기다리는 section 수다(Wait — 반사 capture는 0일 때만 찍는다, 30.3절 RS7b4).
    uint64 WaitingSections() const noexcept {
        return waiting_;
    }

    // 하늘 머티리얼로 그리는 section이 있는가다(53.2절 FU2 — UE bSceneHasSkyMaterial). 참이면
    // 실시간 sky light capture가 대기 계산 대신 그 메시를 찍는다.
    bool HasSkySections() const noexcept {
        return skySections_ > 0;
    }

    // 이번 적용에서 바뀐 살아 있는 행(오름차순)과 지운 행(오름차순)이다. 다음 적용 전까지 유효하다.
    Span<const uint32> DirtyRows() const noexcept {
        return dirtyRows_.View();
    }

    Span<const uint32> RemovedRows() const noexcept {
        return removedRows_.View();
    }

    // section 머티리얼이나 그리기 항목, BasePassDrawState가 바뀐 행과 지운 행이다(중복 없음, 순서는
    // 정하지 않는다).
    // ClearChangedSectionRows까지 여러 적용에 걸쳐 쌓인다(Polyte 섹션 상태 표 — Docs/Design/Polyte
    // 6.3절).
    Span<const uint32> ChangedSectionRows() const noexcept {
        return changedSectionRows_.View();
    }

    void ClearChangedSectionRows() noexcept;

    // 성공한 적용 수다(장면의 프레임 번호 — ViewHistory의 "직전 프레임" 판정, 22.4절 개정 24).
    uint64 ApplyCount() const noexcept {
        return applyCount_;
    }

    // 마지막으로 성공한 적용의 프레임 번호다(처음 0).
    uint64 LastFrame() const noexcept {
        return lastFrame_;
    }

    // 천 갱신이 값을 바꾼(그 행 ShapeFrame을 올린) 마지막 프레임이다(처음 0 — 38.5e절 RS12e). 천
    // CX8c는 매 packet 갱신을 보내므로 렌더러는 갱신 목록 유무가 아니라 이 값으로 장면
    // 바뀜(PathTracing 누적 무효화)을 판단한다.
    uint64 ClothChangeFrame() const noexcept {
        return clothChangeFrame_;
    }

    // 지금까지 무시한 계약 위반 명령 수다(시험·진단).
    uint64 ContractViolations() const noexcept {
        return contractViolations_;
    }

    // 장면 광원 테이블이다(24.2절 — 렌더러가 인스턴스 적용 뒤 Apply한다).
    RenderLightTable& Lights() noexcept {
        return lights_;
    }

    const RenderLightTable& Lights() const noexcept {
        return lights_;
    }

    // 장면 반사 capture 테이블이다(30.3절 RS7b — 렌더러가 광원 뒤에 Apply한다).
    ReflectionCaptureTable& ReflectionCaptures() noexcept {
        return captures_;
    }

    const ReflectionCaptureTable& ReflectionCaptures() const noexcept {
        return captures_;
    }

    // 볼륨 라이트맵 테이블이다(30.6.10절 RS7e4).
    RenderVolumeLightmapTable& VolumeLightmaps() noexcept {
        return volumeLightmaps_;
    }

    const RenderVolumeLightmapTable& VolumeLightmaps() const noexcept {
        return volumeLightmaps_;
    }

    // 라이트맵 texel 상태다(42.5g절 — 편집기가 준 장면만 비어 있지 않다).
    RenderLightmapTexelTable& LightmapTexels() noexcept {
        return lightmapTexels_;
    }

    const RenderLightmapTexelTable& LightmapTexels() const noexcept {
        return lightmapTexels_;
    }

    // 장면 decal 테이블이다(30.5절 RS7d — 렌더러가 반사 capture 뒤에 Apply한다).
    RenderDecalTable& Decals() noexcept {
        return decals_;
    }

    const RenderDecalTable& Decals() const noexcept {
        return decals_;
    }

    // 장면 지역 안개 볼륨 테이블이다(40.5e절 LFV1 — 렌더러가 decal 뒤에 Apply한다).
    RenderLocalFogVolumeTable& LocalFogVolumes() noexcept {
        return localFogVolumes_;
    }

    const RenderLocalFogVolumeTable& LocalFogVolumes() const noexcept {
        return localFogVolumes_;
    }

    // 장면 이종 볼륨 표다(47.5a절 HV1 — 렌더러가 지역 안개 볼륨 뒤에 Apply한다).
    RenderHeterogeneousVolumeTable& HeterogeneousVolumes() noexcept {
        return heterogeneousVolumes_;
    }

    const RenderHeterogeneousVolumeTable& HeterogeneousVolumes() const noexcept {
        return heterogeneousVolumes_;
    }

    // 장면이 가진 파라미터 컬렉션 값이다(Docs/Design/MaterialSystem 9.9절). 렌더러가 Apply하고,
    // 이어지는 ApplyMaterialChanges가 그 값으로 그림자 깊이를 그리는 행의 MaterialRevision을
    // 올린다.
    SceneParameterCollections& ParameterCollections() noexcept {
        return parameterCollections_;
    }

    const SceneParameterCollections& ParameterCollections() const noexcept {
        return parameterCollections_;
    }

    // 장면의 가상 텍스처 볼륨이다(Docs/Design/VirtualTexture 5.3절). 렌더러가 이종 볼륨 뒤에
    // Apply하고 Polyte를 쓸지 정한 뒤 Choose한다.
    RenderVirtualTextureVolumeTable& VirtualTextureVolumes() noexcept {
        return virtualTextureVolumes_;
    }

    const RenderVirtualTextureVolumeTable& VirtualTextureVolumes() const noexcept {
        return virtualTextureVolumes_;
    }

    // 게임이 부른 다시 그리기와 미리 부르기를 받는다(8.3–8.4절). VirtualTextureVolumes의 Apply 뒤에
    // 부른다. 볼륨의 가상 텍스처를 실제로 만드는 볼륨이 다른 것이어도 그 가상 텍스처에 적용한다.
    // 없는 볼륨이면 Error를 남기고 버린다.
    void ApplyVirtualTextureRequests(const SceneChangeList& changes) noexcept;

    // 아직 시작하지 않은 미리 부르기다. RuntimeVirtualTextures::TakePreloads가 가져가고 비운다.
    Array<VirtualTexturePreloadRequest>& PendingVirtualTexturePreloads() noexcept {
        return virtualTexturePreloads_;
    }

    // 기다리는 미리 부르기를 모두 실패로 끝낸다. 가상 텍스처를 그리지 않는 렌더러가 부른다.
    void FailVirtualTexturePreloads(ErrorCode error) noexcept;

    // 장면을 그리지 않는 동안 쌓아 두는 미리 부르기의 상한이다. 넘는 것은 CapacityExceeded다.
    static constexpr usize MaxPendingVirtualTexturePreloads = 256;

    // 메시를 바꾸기 전의 준비 요청이다(53.14.8절). 광선 장면이 보고 끝낸다. 끝난 것과 취소한 것도
    // ReleaseSettledMeshPrepares까지 들어 있다.
    Span<RenderMeshPrepareRequest> MeshPrepares() noexcept {
        return Span<RenderMeshPrepareRequest>(meshPrepares_.Data(), meshPrepares_.Size());
    }

    bool HasWaitingMeshPrepares() const noexcept;

    // 끝난 요청과 취소한 요청이 잡은 메시와 머티리얼의 사용자를 놓는다. 렌더러가 메시와 머티리얼을
    // 지우기 전에 모든 장면에 부른다.
    void ReleaseSettledMeshPrepares(RenderMeshTable& meshes,
                                    RenderMaterialTable& materials) noexcept;

    // 이번 적용에서 가상 텍스처의 그림이 바뀐 범위를 모은다(8.3절).
    // UpdateVirtualTexturePrimitives와 머티리얼 변화의 적용 뒤에 부른다. materials는 이 장면이 쓰는
    // 테이블이다.
    void CollectVirtualTextureDamage(const RenderMaterialTable& materials) noexcept;

    // 다시 그려야 하는 가상 텍스처의 범위다. 지형의 것은 TerrainVirtualTextures().Damage()에 따로
    // 있다. 이 장면의 가상 텍스처를 고치는 쪽이 쓰고 비운다.
    VirtualTextureDamage& PendingVirtualTextureDamage() noexcept {
        return virtualTextureRows_.Damage();
    }

    // 가상 텍스처를 가진 row(VirtualTextureRows에 있는 행)를 지금 페이지에 그리는가다. 게임이 숨긴
    // 것과 인스턴스가 없는 묶음은 그리지 않는다. 8.2절로 주 pass에서 뺀 것은 그린다.
    bool DrawsInVirtualTextures(uint32 row) const noexcept;

    // 런타임 가상 텍스처에 그리는 행이다(Docs/Design/VirtualTexture 8.2절).
    const VirtualTexturePrimitives& VirtualTextureRows() const noexcept {
        return virtualTextureRows_;
    }

    // 주 pass에서 뺄 행을 다시 정하고 플래그나 그리기 거리가 바뀐 행을 변경 행으로 둔다. 가상
    // 텍스처 볼륨을 고른 뒤, Polyte 섹션과 GPU Scene 갱신 앞에 적용마다 부른다. enabled는 가상
    // 텍스처가 켜졌는가, shown은 뺄 물체를 보이는 view가 이번 packet에 있는가다. 바뀐 행이 있으면
    // 참이다. packet에 변경이 없어도 장면의 그림이 달라진다.
    bool UpdateVirtualTexturePrimitives(bool enabled, bool shown) noexcept;

    // 지형 component를 적용한다(45.2.3절 TNR1). 렌더러가 지역 안개 볼륨 뒤, 머티리얼 제거 앞에
    // 부른다. Reserve가 성공한 뒤에만 부른다.
    void ApplyTerrains(const SceneChangeList& changes, RenderMaterialTable& materials,
                       GpuScene& gpuScene) noexcept;

    // 지형의 최대 WPO 변위를 GPU 행에 적는다(RenderTerrainTable::UpdateWorldOffsets). 머티리얼의
    // 변화까지 적용한 뒤, GpuScene::Update 앞에 부른다.
    void UpdateTerrainWorldOffsets(const RenderMaterialTable& materials,
                                   GpuScene& gpuScene) noexcept {
        terrains_.UpdateWorldOffsets(materials, gpuScene);
    }

    // 가상 텍스처에 그리는 지형이다(Docs/Design/VirtualTexture 8.2절). 행 번호는 Terrains의 것이다.
    RenderTerrainVirtualTextures& TerrainVirtualTextures() noexcept {
        return terrainVirtualTextures_;
    }

    const RenderTerrainVirtualTextures& TerrainVirtualTextures() const noexcept {
        return terrainVirtualTextures_;
    }

    // 장면 지형 테이블이다(45.2.3절 TNR1).
    RenderTerrainTable& Terrains() noexcept {
        return terrains_;
    }

    const RenderTerrainTable& Terrains() const noexcept {
        return terrains_;
    }

    // 장면 capture sky light의 계획 값이다(30.3절 RS7b5c2 — Renderer가 쓴다).
    SkySceneCaptureState& SkySceneCapture() noexcept {
        return skySceneCapture_;
    }

    const SkySceneCaptureState& SkySceneCapture() const noexcept {
        return skySceneCapture_;
    }

    // 움직이지 않는 Movable 진단이다(43.5h절 — Renderer와 RendererGpu가 쓴다).
    IdleMovableShadows& IdleMovables() noexcept {
        return idleMovables_;
    }

    const IdleMovableShadows& IdleMovables() const noexcept {
        return idleMovables_;
    }

    // 지금까지 그리기 항목 키를 다시 만든 행 수다(캐시 관찰 — 시험).
    uint64 DrawItemRebuilds() const noexcept {
        return drawItemRebuilds_;
    }

private:
    bool CheckLive(RenderInstanceId id, const char* command) noexcept;
    void Violation(const char* command, RenderInstanceId id, const char* reason) noexcept;
    void MarkDirty(uint32 row, uint64 frame) noexcept;
    // 모양이 달라진 까닭이다. 가상 그림자의 캐시 방식이 가려 본다(ShadowShapeFrame).
    enum class ShapeCause : uint8 {
        // 스킨 자세, 천, WPO를 끄는 거리다.
        Vertices,
        Transform,
        Other
    };

    // 행의 캐시 방식이 이 까닭을 보는가다.
    bool ShadowSees(uint32 row, ShapeCause cause) const noexcept;
    // 자리의 갱신이 아닌 까닭으로 모양이 바뀐 프레임을 적는다(ShapeFrame, ShadowShapeFrame).
    void MarkRowShape(uint32 row, uint64 frame, ShapeCause cause = ShapeCause::Other) noexcept;
    // MarkRowShape에 더해 변경 행으로 둔다.
    void MarkShapeDirty(uint32 row, uint64 frame, ShapeCause cause = ShapeCause::Other) noexcept;
    void UpdateWorldState(uint32 row) noexcept;
    // meshBounds_에 WPO 최대 변위를 더해 worldBounds_를 정한다(UE PadBounds).
    void UpdatePaddedBounds(uint32 row) noexcept;
    // section 판정과 그리기 항목을 다시 만든다. 켜진 WPO나 최대 변위가 바뀌었으면 참이다(GPU Scene
    // 항목과 bounds가 바뀐다 — 53.5절).
    bool RebuildDrawItems(uint32 row, const RenderMaterialTable& materials) noexcept;
    void MarkSectionsChanged(uint32 row) noexcept;
    // skinned 행에 skin 헤더 자리를 준다. 용량은 Reserve가 확보했다.
    void TakeSkinSlot(uint32 row) noexcept;
    // 가상 텍스처에 그리는 row의 그림을 정하는 값들의 해시다(VirtualTexture 8.3절). 인스턴스 묶음의
    // 자리마다의 값은 넣지 않는다. 그쪽은 바뀐 자리만 따로 본다.
    uint64 VirtualTextureStamp(uint32 row, const RenderMaterialTable& materials) const noexcept;
    // LOD의 목록을 받는다(55.6절, VirtualTexture 6.2.1절). 계약에 맞지 않는 목록은 버리고 앞의
    // 것을 남긴다.
    void ApplyInstanceLods(const SceneChangeList& changes, RenderMeshTable& meshes,
                           RenderMaterialTable& materials, uint64 frame) noexcept;
    // 목록이 잡은 메시와 머티리얼의 사용자를 놓는다. 목록은 부른 쪽이 비우거나 바꾼다.
    void ReleaseInstanceLods(uint32 row, RenderMeshTable& meshes,
                             RenderMaterialTable& materials) noexcept;
    // 구조가 바뀐 머티리얼을 목록에 가진, 가상 텍스처에 그리는 행의 그림을 다시 본다. all이면
    // 그런 모든 행이다.
    void TouchInstanceLods(const RenderMaterialTable& materials, bool all) noexcept;
    // update가 바꾸는 자리들의 지금 세계 상자다. 자리가 너무 많으면 묶음 전체다.
    Box<double> InstanceGroupUpdateBox(uint32 row, const RenderInstanceGroupUpdate& update,
                                       bool whole) const noexcept;
    void RemoveRow(uint32 row, RenderMeshTable& meshes, RenderMaterialTable& materials) noexcept;
    // 행을 유지한 채 메시를 바꾼다(53.14절). 맞지 않는 갱신은 그 행을 뺀다.
    void ApplyMeshUpdates(const SceneChangeList& changes, RenderMeshTable& meshes,
                          RenderMaterialTable& materials, uint64 frame) noexcept;
    // 맞지 않는 메시 갱신의 이유다(맞으면 nullptr).
    const char* MeshUpdateViolation(const RenderInstanceMeshUpdate& update,
                                    const RenderMeshTable& meshes,
                                    const RenderMaterialTable& materials) const noexcept;
    // 종류와 메시, section 목록이 서로 맞는가다(위반이면 이유 — 통과면 nullptr).
    static const char* MeshSectionsViolation(RenderInstanceKind kind, const RenderMesh* mesh,
                                             Span<const RenderMaterialId> sectionMaterials,
                                             Span<const uint8> sectionStates,
                                             const RenderMaterialTable& materials) noexcept;
    // 새 준비 요청을 받는다. 맞지 않는 요청은 Error를 남기고 실패로 끝낸다.
    void ApplyMeshPrepares(const SceneChangeList& changes, RenderMeshTable& meshes,
                           RenderMaterialTable& materials) noexcept;
    // 빼는 행의 요청을 NotFound로 끝낸다. 없으면 아무것도 하지 않는다.
    void FailMeshPrepare(uint32 row, RenderMeshTable& meshes,
                         RenderMaterialTable& materials) noexcept;
    void RemoveMeshPrepare(usize index, RenderMeshTable& meshes,
                           RenderMaterialTable& materials) noexcept;
    // section의 상태 플래그와 메시가 끈 표시를 합친 값이다.
    static uint8 SectionFlagsOf(const RenderMesh& mesh, Span<const uint8> states,
                                usize section) noexcept;
    void ApplyIndirectMeshes(const SceneChangeList& changes, RenderMeshTable& meshes,
                             RenderMaterialTable& materials) noexcept;
    // 간접 메시와 머티리얼의 사용자를 놓고 비운다. 없으면 아무것도 하지 않는다.
    void ReleaseIndirectMesh(uint32 row, RenderMeshTable& meshes,
                             RenderMaterialTable& materials) noexcept;
    // 간접 메시의 항목을 다시 만든다. 없으면 아무것도 하지 않는다.
    void RebuildIndirectItems(uint32 row, const RenderMaterialTable& materials) noexcept;
    bool UsesIndirectMesh(uint32 row) const noexcept {
        return indirectRows_[row] != nullptr && !indirectRows_[row]->mesh.IsNull() &&
               !rows_[row].hasPolyteMesh;
    }

    // Polyte 대체 목록이 명령의 계약을 지키는가다(위반이면 이유 — 통과면 nullptr).
    static const char* PolyteOverrideViolation(uint32 flags, usize sectionCount,
                                               Span<const RenderMaterialId> polyteMaterials,
                                               const RenderMaterialTable& materials) noexcept;
    // 대체 목록과 그 항목이 들어갈 자리를 잡는다. 적용은 실패하지 않는다.
    Result<void> ReservePolyteOverrides(const SceneChangeList& changes) noexcept;
    Result<void> ReservePolyteOverride(uint32 row, usize sectionCount) noexcept;
    // 행의 대체 목록을 바꾸고 머티리얼 사용자를 맞춘다. 모든 칸이 null이면 빈 목록이 된다. 항목은
    // RebuildDrawItems가 다시 만든다.
    void SetPolyteOverride(uint32 row, Span<const RenderMaterialId> polyteMaterials,
                           RenderMaterialTable& materials) noexcept;
    // section 하나의 대체를 바꾼다. 바뀌었으면 참이다.
    bool AssignPolyteOverride(uint32 row, uint32 section, RenderMaterialId material,
                              RenderMaterialTable& materials) noexcept;
    // 행의 대체 목록이 적용되는가다(Docs/Design/Polyte 12.3절).
    bool AppliesPolyteOverride(uint32 row) const noexcept;
    // Polyte로 그릴 항목을 다시 만들고 그 머티리얼의 값을 summary에 모은다. 적용되는 대체가 없으면
    // 항목을 비우고 거짓을 준다.
    bool RebuildPolyteItems(uint32 row, const RenderMaterialTable& materials,
                            SectionMaterialSummary& summary) noexcept;
    // 쓸 수 없는 대체를 머티리얼마다 한 번 알린다.
    void ReportUnusablePolyteOverride(RenderMaterialId material,
                                      const MeshSectionMaterial& chosen) noexcept;
    // section의 BasePass 항목이다. 라이트맵으로 그리면 그 atlas와 UV 쌍을 갖는다.
    DrawItemKey BasePassItem(uint32 row, RenderMeshId mesh, uint32 section,
                             const RenderMaterial& material, RenderMaterialId id,
                             graphics::CullMode cull) const noexcept;
    // 라이트맵으로 그리는 항목이면 atlas와 UV 쌍을 넣는다(30.6.3절).
    DrawItemKey WithLightmap(uint32 row, const RenderMaterial& material,
                             DrawItemKey item) const noexcept;

    // 이번 적용이 이미 추가하거나 고친 행도 뺄 수 있다.
    void RemoveTouchedRow(uint32 row, RenderMeshTable& meshes,
                          RenderMaterialTable& materials) noexcept;
    // 행의 section 머티리얼과 상태를 바꾸고 머티리얼 사용자를 맞춘다. 앞에 있던 머티리얼의 판정은
    // 이어받는다.
    void SetSections(uint32 row, const RenderMesh* mesh,
                     Span<const RenderMaterialId> sectionMaterials, Span<const uint8> sectionStates,
                     RenderMaterialTable& materials) noexcept;
    // 행의 구운 조명을 바꾸고 atlas 사용자와 라이트맵 인스턴스 수를 맞춘다.
    void SetStaticLighting(uint32 row, const RenderStaticLightingDesc& lighting,
                           const RenderUnbuiltLightmapDesc& unbuilt) noexcept;
    void ResetSkin(uint32 row) noexcept;

    // 인스턴스 추가의 종류·메시·section 머티리얼 검사다(위반이면 이유 — 통과면 nullptr).
    static const char* AddKindViolation(const RenderInstanceDesc& desc,
                                        const RenderMeshTable& meshes,
                                        const RenderMaterialTable& materials) noexcept;

    // 구운 정적 조명 값 검사다(위반이면 이유 — 통과면 nullptr). mesh는 살아 있는 메시거나, 입자면
    // null이다.
    const char* StaticLightingViolation(RenderInstanceKind kind, const RenderMesh* mesh,
                                        const RenderStaticLightingDesc& lighting,
                                        const RenderUnbuiltLightmapDesc& unbuilt) const noexcept;

    // 행 하나의 section 머티리얼·판정·그리기 항목이다(Reserve가 용량을 확보한다).
    struct RowSections {
        explicit RowSections(Allocator& allocator) noexcept
            : materials(allocator), states(allocator), items(allocator) {
        }

        Array<RenderMaterialId> materials;
        Array<SectionState> states;
        Array<DrawItemKey> items;
        // 지금 MissingDefault인 section 수다.
        uint32 missingDefault = 0;
        // 지금 Wait인 section 수다.
        uint32 waiting = 0;
        // Sky 항목을 가진 section 수다(53.2절 FU2).
        uint32 sky = 0;
        // 켜진 WPO 머티리얼이 있는가와 그 최대 변위(cm, 0이면 제한 없음 — 53.5절)다.
        bool worldOffsetActive = false;
        float worldOffsetExtent = 0.0f;
        // 거리와 상관없이 늘 평가하는 WPO 머티리얼이 있는가다.
        bool worldOffsetAlways = false;
        // 변위 머티리얼이 표면을 미는 가장 긴 거리(인스턴스 배율 1의 cm)와, bounds에 더한 길이다.
        float displacementReach = 0.0f;
        float boundsPad = 0.0f;
        // 위 둘 가운데 행의 메시만 본 것이다(LOD 목록이 없으면 같다).
        bool firstLodWorldOffsetActive = false;
        float firstLodWorldOffsetExtent = 0.0f;
        // 화소 애니메이션 머티리얼의 불투명 section이 있는가다(54.1절 5).
        bool pixelAnimation = false;
        // 화소의 모양이 시간이나 카메라에 따라 달라지는 section이 있는가다.
        bool animatesPixelShape = false;
        // 거리장에 넣을 수 있는 머티리얼 구성인가다(37.5b절 1).
        bool distanceField = false;
        PolyteMaterials polyte = PolyteMaterials::Unsupported;
        // 그리는 메시가 Polyte를 가졌는가다.
        bool hasPolyteMesh = false;
        // section의 원래 머티리얼에 켜진 WPO가 있는가다.
        bool rayWorldOffsetActive = false;
        // Polyte 대체 목록이 적용되는가와, 그것으로 그릴 수 있는가다(Docs/Design/Polyte 12.3절).
        bool appliesPolyteOverride = false;
        bool usesPolyteOverride = false;
        // 판정을 다시 만든 횟수다(행을 다시 써도 이어 센다).
        uint64 materialStamp = 0;
        uint64 indirectStamp = 0;
    };

    // 행 하나의 간접 메시다(53.14.7절). mesh가 null이면 쓰지 않는다.
    struct RowIndirectMesh {
        explicit RowIndirectMesh(Allocator& allocator) noexcept
            : materials(allocator), states(allocator), items(allocator) {
        }

        RenderMeshId mesh;
        Array<RenderMaterialId> materials;
        // section마다의 RenderSectionStateFlag와 메시가 끈 표시다.
        Array<SectionState> states;
        Array<DrawItemKey> items;
        // 지금 Wait인 section 수다.
        uint32 waiting = 0;
    };

    // 묶음 행의 둘째 LOD부터의 섹션이다(55.6절). 첫 LOD는 rows_가 갖는다.
    struct RowLods {
        explicit RowLods(Allocator& allocator) noexcept : lods(allocator) {
        }

        // 쓰는 것은 앞의 count개다. 나머지는 용량만 남긴 것이다.
        Array<RowSections> lods;
        uint32 count = 0;
    };

    // 메시의 어느 LOD도 받쳐 주지 못해 Flags가 빼는 bit다(26.5절).
    uint32 UnsupportedFlagsOf(uint32 row) const noexcept;

    Span<const RowSections> CoarserLods(uint32 row) const noexcept {
        return row < rowLods_.Size() && rowLods_[row]
                   ? rowLods_[row]->lods.View().Slice(0, rowLods_[row]->count)
                   : Span<const RowSections>();
    }

    Span<RowSections> CoarserLods(uint32 row) noexcept {
        return row < rowLods_.Size() && rowLods_[row]
                   ? rowLods_[row]->lods.View().Slice(0, rowLods_[row]->count)
                   : Span<RowSections>();
    }

    // LOD 목록의 둘째 LOD부터 그리기 항목을 담을 자리를 잡는다.
    Result<void> ReserveRowLods(const SceneChangeList& changes, usize rowCount) noexcept;
    // 목록에서 둘째 LOD부터의 섹션을 다시 만든다. 묶음이 아니거나 고를 수 없으면 비운다. 그리기
    // 항목은 RebuildDrawItems가 만든다.
    void ResetRowLods(uint32 row, const RenderMeshTable& meshes) noexcept;
    // section 판정과 그리기 항목을 만들고 머티리얼의 값을 summary에 더한다. order는 LOD 목록의
    // 순번이고 0은 행의 메시다.
    void BuildSectionItems(uint32 row, uint32 order, RenderMeshId mesh, RowSections& sections,
                           const RenderMaterialTable& materials,
                           SectionMaterialSummary& summary) noexcept;
    // 섹션이 고른 머티리얼이 바뀐 까닭을 로그에 남긴다.
    void ReportSectionChoice(uint32 row, uint32 order, uint32 section, const SectionState& state,
                             RenderMaterialId own) const noexcept;
    // 섹션 수를 센 값에서 sections의 몫을 뺀다.
    void DropSectionCounts(RowSections& sections) noexcept;
    // 머티리얼의 변화 가운데 sections가 쓰는 가장 큰 것이다.
    RenderMaterialChange ChangeOf(const RowSections& sections, const RenderMaterialTable& materials,
                                  RenderMaterialChange defaultChange) const noexcept;
    // 머티리얼 하나의 변화다. 이 장면에서 읽는 컬렉션 값이 바뀐 것은 머티리얼의 값이 바뀐 것과
    // 같다(MaterialSystem 9.9절).
    RenderMaterialChange ChangeOf(RenderMaterialId id,
                                  const RenderMaterialTable& materials) const noexcept;

    // 행 하나의 Polyte 대체 머티리얼이다. materials가 비면 대체가 없다.
    struct RowPolyteOverride {
        explicit RowPolyteOverride(Allocator& allocator) noexcept
            : materials(allocator), items(allocator) {
        }

        Array<RenderMaterialId> materials;
        Array<DrawItemKey> items;
    };

    // 행 하나의 skin pose다(38.5a절 RS12a — skinned 인스턴스만 채운다).
    struct RowSkin {
        explicit RowSkin(Allocator& allocator) noexcept
            : current(allocator), previous(allocator), currentWeights(allocator),
              previousWeights(allocator) {
        }

        Array<RenderSkinBone> current;
        Array<RenderSkinBone> previous;
        Array<float> currentWeights;
        Array<float> previousWeights;
        // pose 갱신을 받은 마지막 프레임이다(그 프레임에만 이전이 따로 있다).
        uint64 poseFrame = 0;
        // 메시를 바꾼 마지막 프레임이다(그 프레임의 첫 pose만 이전 pose를 받는다 — 53.14절).
        uint64 meshFrame = 0;
    };

    // 스플라인 메시 행의 곡선이다(56.4절).
    struct RowSplineMesh {
        RenderSplineMeshDesc current;
        RenderSplineMeshDesc previous;
        // 갱신을 받은 마지막 프레임이다(같은 프레임 두 번째 갱신 구분).
        uint64 updateFrame = 0;
        // 이어지지 않는 변화(추가, teleport)가 온 마지막 프레임이다. 그 프레임 동안 이전 = 현재다.
        uint64 resetFrame = 0;
    };

    // 천 결과 하나의 자리다(38.5e절 RS12e). 값은 행 값 배열의 [start, start + count)가 위치,
    // [start + count, start + 2 × count)가 법선이다.
    struct ClothEntry {
        uint32 dataIndex = 0;
        usize start = 0;
        usize count = 0;
        RenderSkinBone clothToLocal;
        // 이전과 현재가 다른가다(현재 자리에만 쓴다).
        bool moving = false;
    };

    // 행 하나의 천 결과다(skinned 인스턴스만 채운다). previous는 current와 같은 순서·같은 수다.
    struct RowCloth {
        explicit RowCloth(Allocator& allocator) noexcept
            : current(allocator), currentValues(allocator), previous(allocator),
              previousValues(allocator) {
        }

        Array<ClothEntry> current;
        Array<Vec3> currentValues;
        Array<ClothEntry> previous;
        Array<Vec3> previousValues;
        float blendWeight = 1.0f;
        Vec3 worldScale = Vec3(1.0f, 1.0f, 1.0f);
        // 천 갱신을 받은 마지막 프레임이다(그 프레임에만 이전이 따로 있다).
        uint64 updateFrame = 0;
        // teleport 갱신을 받은 마지막 프레임이다(그 프레임 뒤 갱신도 이전 = 새 값 — 변환 규칙).
        uint64 teleportFrame = 0;
    };

    // 천 갱신 하나를 검사한다(위반이면 이유 — 통과면 nullptr).
    const char* ClothUpdateViolation(const RenderClothUpdate& update,
                                     const RenderMeshTable& meshes) const noexcept;
    // 검사를 통과한 천 갱신을 적용한다(용량은 Reserve가 확보했다). 직전 현재와 달랐으면(구성·값·
    // 행렬·섞기 무게·world scale) true다(그때만 ShapeFrame을 올린다 — 천 14.3절).
    bool ApplyClothUpdate(const RenderClothUpdate& update, uint64 frame) noexcept;
    void ResetCloth(uint32 row) noexcept;
    Result<void> ReserveInstanceGroups(const SceneChangeList& changes) noexcept;
    void ApplyInstanceGroupUpdates(const SceneChangeList& changes, uint64 frame) noexcept;
    void SettleInstanceGroups(uint64 frame) noexcept;
    bool IsSplineMesh(uint32 row) const noexcept {
        return alive_[row] && kind_[row] == RenderInstanceKind::SplineMesh;
    }

    // 추가할 스플라인 메시 행의 자료를 만든다.
    Result<void> ReserveSplineMeshes(const SceneChangeList& changes) noexcept;
    void ApplySplineMeshUpdates(const SceneChangeList& changes,
                                const RenderMaterialTable& materials, uint64 frame) noexcept;
    // 직전 프레임에 휘었고 이번에 갱신이 없는 행은 이전 = 현재로 바꾼다.
    void SettleSplineMeshes(uint64 frame) noexcept;
    // 값을 받은 적 없는 행이 이번에 값을 받으면 자료를 만든다.
    Result<void> ReserveCustomPrimitiveData(const SceneChangeList& changes) noexcept;
    void ApplyCustomPrimitiveDataUpdates(const SceneChangeList& changes,
                                         const RenderMaterialTable& materials,
                                         uint64 frame) noexcept;
    // 직전 프레임에 바뀌었고 이번에 그대로인 행은 이전 값을 지금 값에 맞춘다.
    void SettleCustomPrimitiveData(uint64 frame) noexcept;
    // 그림자나 깊이 그리기가 행의 머티리얼을 쓰는가다(random과 custom data가 그림자 모양을 바꿀 수
    // 있다).
    bool DepthUsesMaterial(uint32 row) const noexcept;
    // 표면을 미는 머티리얼이 있는가다. Polyte는 그런 섹션을 깊이 방식과 상관없이 머티리얼로
    // 래스터한다.
    bool HasDisplacedMaterial(uint32 row, const RenderMaterialTable& materials) const noexcept;
    // GPU 행 목록에 행을 넣는다(MarkDirty와 달리 묶음의 모든 자리를 표시하지 않는다).
    void ListDirty(uint32 row, uint64 frame) noexcept;

    Allocator* allocator_;
    RenderSceneId id_;
    Array<uint32> generation_;
    Array<bool> alive_;
    Array<RenderMeshId> mesh_;
    Array<RenderLocalBounds> localBounds_;
    Array<Mat4d> localToWorld_;
    Array<Mat4d> previousLocalToWorld_;
    Array<Vec3d> actorWorldPosition_;
    Array<uint32> flags_;
    // 메시가 뒷받침하지 못해 Flags가 빼는 bit다. 그림자를 드리우는 섹션이 없으면 그림자의 bit다.
    Array<uint32> hiddenFlags_;
    Array<Color> wireframeColor_;
    Array<bool> drawsBackFaces_;
    Array<RenderCustomDepthDesc> customDepth_;
    Array<RenderOcclusionTest> occlusionTest_;
    Array<RenderStaticLightingDesc> staticLighting_;
    Array<RenderUnbuiltLightmapDesc> unbuiltLightmap_;
    Array<uint64> staticLightingFrame_;
    Array<DrawDistanceRange> drawDistance_;
    Array<float> distanceFieldSelfShadowBias_;
    Array<bool> evaluateWorldOffset_;
    Array<bool> worldOffsetWritesVelocity_;
    Array<double> worldOffsetDisableDistance_;
    Array<int32> sortPriority_;
    Array<float> sortDistanceOffset_;
    // WPO 변위를 더하기 전의 world bounds다.
    Array<BoxSphereBounds<double>> meshBounds_;
    Array<BoxSphereBounds<double>> worldBounds_;
    // 다음 적용이 변경 행으로 둘 행이다(적용 밖에서 바뀐 행).
    Array<bool> dirtyPending_;
    // changedSectionRows_에 이미 있는가다.
    Array<bool> sectionsChanged_;
    Array<bool> negativeDeterminant_;
    Array<uint64> dirtyFrame_;
    Array<uint64> shapeFrame_;
    Array<uint64> shadowShapeFrame_;
    Array<RenderShadowCacheBehavior> shadowCacheBehavior_;
    Array<uint64> materialRevision_;
    // 변환 갱신을 받은 마지막 프레임이다(같은 프레임 두 번째 갱신 구분, 직전 이동 목록 판정).
    Array<uint64> transformFrame_;
    // teleport 갱신을 받은 마지막 프레임이다(그 프레임 동안 이전 = 현재).
    Array<uint64> teleportFrame_;
    Array<RowSections> rows_;
    // LOD 목록을 받은 적이 있는 묶음 행만 있다.
    Array<UniquePtr<RowLods>> rowLods_;
    SceneInstanceLods instanceLods_;
    Array<RenderInstanceKind> kind_;
    Array<RowSkin> skins_;
    Array<uint32> skinSlot_;
    Array<uint32> freeSkinSlots_;
    Array<RowCloth> cloths_;
    // InstancedStaticMesh 행의 자료다. 다른 행은 null이다.
    Array<UniquePtr<RenderInstanceGroup>> groups_;
    // 이번 프레임과 직전 프레임에 자리가 움직인 묶음 행이다.
    Array<uint32> groupsMovedThis_;
    Array<uint32> groupsMovedLast_;
    // 간접 메시를 받은 행의 자료다. 한 번도 받지 않은 행은 null이다.
    Array<UniquePtr<RowIndirectMesh>> indirectRows_;
    // Polyte 대체 머티리얼을 받은 행의 자료다. 한 번도 받지 않은 행은 null이다.
    Array<UniquePtr<RowPolyteOverride>> polyteOverrides_;
    // 쓸 수 없다고 이미 알린 대체 머티리얼이다.
    Array<RenderMaterialId> reportedPolyteOverrides_;
    PolyteOverrideRules polyteOverrideRules_;
    bool polyteOverrideRulesChanged_ = false;
    // SplineMesh 행의 자료다. 한 번도 그 종류가 아니었던 행은 null이다.
    Array<UniquePtr<RowSplineMesh>> splines_;
    // 이번 프레임과 직전 프레임에 휜 행이다.
    Array<uint32> splinesMovedThis_;
    Array<uint32> splinesMovedLast_;
    // 행의 custom primitive data다. 한 번도 값을 받지 않은 행은 null이다.
    Array<UniquePtr<RowCustomPrimitiveData>> customPrimitiveData_;
    // 이번 프레임과 직전 프레임에 값이 바뀐 행이다.
    Array<uint32> customDataChangedThis_;
    Array<uint32> customDataChangedLast_;
    WorkerScheduler* scheduler_ = nullptr;
    // SetSections가 앞의 머티리얼과 판정을 옮겨 두는 자리다(행 사이 공용).
    Array<RenderMaterialId> keptMaterials_;
    Array<SectionState> keptStates_;
    // 천 갱신 적용 중 이전 값을 모으는 자리다(행 사이 공용).
    Array<ClothEntry> clothScratchEntries_;
    Array<Vec3> clothScratchValues_;
    Array<uint32> dirtyRows_;
    Array<uint32> removedRows_;
    Array<uint32> changedSectionRows_;
    Array<uint32> movedThisFrame_;
    Array<uint32> movedLastFrame_;
    // 항목이 있는 Particles 행이다(다음 SetParticleDraws가 비운다).
    Array<uint32> particleDrawRows_;
    RenderLightTable lights_;
    ReflectionCaptureTable captures_;
    RenderDecalTable decals_;
    RenderLocalFogVolumeTable localFogVolumes_;
    RenderHeterogeneousVolumeTable heterogeneousVolumes_;
    RenderVirtualTextureVolumeTable virtualTextureVolumes_;
    VirtualTexturePrimitives virtualTextureRows_;
    Array<VirtualTexturePreloadRequest> virtualTexturePreloads_;
    // 행마다 하나 이하다.
    Array<RenderMeshPrepareRequest> meshPrepares_;
    // terrains_가 가리키므로 먼저 둔다.
    SceneParameterCollections parameterCollections_;
    RenderTerrainTable terrains_;
    RenderTerrainVirtualTextures terrainVirtualTextures_;
    RenderVolumeLightmapTable volumeLightmaps_;
    RenderLightmapTexelTable lightmapTexels_;
    SkySceneCaptureState skySceneCapture_;
    IdleMovableShadows idleMovables_;
    RenderLightmapAtlasTable* lightmapAtlases_ = nullptr;
    uint32 skinSlotCount_ = 0;
    uint32 liveCount_ = 0;
    uint32 lightmapInstanceCount_ = 0;
    uint64 lastFrame_ = 0;
    uint64 clothChangeFrame_ = 0;
    uint64 applyCount_ = 0;
    uint64 contractViolations_ = 0;
    uint64 drawItemRebuilds_ = 0;
    uint64 missingDefault_ = 0;
    uint64 waiting_ = 0;
    uint64 skySections_ = 0;
    uint32 pendingLoads_ = 0;
    bool texturesSettling_ = false;
    double viewDistanceScale_ = 1.0;
    bool viewDistanceScaleChanged_ = false;
    bool anyDirtyPending_ = false;
};

} // namespace rocks::render
