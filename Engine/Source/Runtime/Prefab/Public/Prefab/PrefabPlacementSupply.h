#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Result.h>
#include <Prefab/PrefabLevelPlacements.h>

namespace rocks {

class NamePool;
class PrefabArchetypeCache;
class TypeRegistry;
struct PrefabPlacement;
enum class ClassDefaultsConfiguration : uint8;

// 레벨 배치를 펼칠 원형을 대는 쪽이다(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.16절).
// PrefabSubsystem::UseSupply에 넘기면 subsystem이 소유하고, World가 끝날 때 쥔 원형과 함께 없앤다.
// 게임 World는 쓰지 않는다(AssetManager에 상주한 prefab을 쓴다).
//
// 예(편집기가 레벨을 열 때 — PrefabEditor의 PrefabEditorSupply):
//   auto supply = UniquePtr<PrefabEditorSupply>::TryMake(allocator, allocator, packages);
//   auto used = world.GetSubsystem<PrefabSubsystem>()->UseSupply(Move(supply.Value()));
//
// World 소유 스레드(Game) 전용이다.
class ROCKS_PREFAB_API PrefabPlacementSupply {
public:
    virtual ~PrefabPlacementSupply() = default;

    // 내주는 원형의 구성이다. 바뀌지 않는다.
    virtual ClassDefaultsConfiguration Configuration() const noexcept = 0;

    // UseSupply가 한 번 부른다. 원형은 types의 타입으로 만든다. cache는 World의 원형 캐시이고
    // Configuration과 같은 구성이다. 셋 모두 이 객체보다 오래 산다. 실패하면 이 공급을 쓰지 않는다.
    virtual Result<void> Bind(PrefabArchetypeCache& cache, TypeRegistry& types,
                              NamePool* names) noexcept = 0;

    // asset을 배치할 수 있는지 열지 않고 본다(편집기가 에셋을 끌고 있는 동안 부른다). 성공해도
    // Resolve는 실패할 수 있다. 기본은 늘 성공이다.
    //
    // 오류: 에셋이 없음 NotFound, prefab이 아님 TypeMismatch.
    virtual Result<void> Check(AssetId asset) const noexcept;

    // asset의 원형이다(PrefabPlacementArchetypes::resolve와 같은 계약).
    virtual Result<PrefabPlacementSource> Resolve(AssetId asset,
                                                  AssetDiagnostic* failure) noexcept = 0;

    // 펼칠 배치의 사본을 이 공급의 원형에 맞춘다(PrefabPlacementArchetypes::adapt). 기본은 그대로
    // 둔다.
    virtual Result<void> Adapt(PrefabPlacement& placement, AssetDiagnostic* failure) noexcept;

    // 참이면 쿠킹 구성에서도 맞지 않는 override를 진단만 남기고 펼친다
    // (PrefabPlacementArchetypes::acceptStaleOverrides).
    virtual bool AcceptsStaleOverrides() const noexcept;

    // 이 공급을 부르는 배치 원형 공급이다. 이 객체보다 오래 쓰면 안 된다.
    PrefabPlacementArchetypes Archetypes() noexcept;
};

} // namespace rocks
