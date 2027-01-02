#pragma once

#include <Core/Memory/Allocator.h>
#include <Prefab/PrefabPlacementSupply.h>
#include <PrefabEditor/PrefabEditorArchetypes.h>

namespace rocks {

// 편집 World의 배치에 편집 중인 prefab을 대는 공급이다(Docs/Design/Prefab/38-Pf10Stages.ko.md
// 16.45.16절). 저장하지 않은 prefab 편집도 들어간다. 닫힌 prefab은 packages가 연다.
//
// 예(EditorLevelSession — 레벨을 넣기 전에):
//   auto supply = UniquePtr<PrefabEditorSupply>::TryMake(allocator, allocator, packages);
//   if (!supply) { return Result<void>::Failure(supply.Error()); }
//   auto used = world.GetSubsystem<PrefabSubsystem>()->UseSupply(Move(supply.Value()));
//
// 수명: allocator와 packages는 이 객체보다 오래 산다. packages와 World의 소유 스레드 전용이다.
class ROCKS_PREFABEDITOR_API PrefabEditorSupply final : public PrefabPlacementSupply {
public:
    PrefabEditorSupply(Allocator& allocator, EditorPackageSet& packages) noexcept;
    ~PrefabEditorSupply() override;

    ClassDefaultsConfiguration Configuration() const noexcept override;
    Result<void> Bind(PrefabArchetypeCache& cache, TypeRegistry& types,
                      NamePool* names) noexcept override;
    // 에셋 색인만 본다. packages에 색인이 없으면 성공이다.
    Result<void> Check(AssetId asset) const noexcept override;
    // 오류: MakePrefabPlacementArchetypes의 resolve와 같다.
    Result<PrefabPlacementSource> Resolve(AssetId asset,
                                          AssetDiagnostic* failure) noexcept override;

private:
    PrefabEditorArchetypes source_;
};

} // namespace rocks
