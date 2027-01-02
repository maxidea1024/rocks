#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Guid.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Prefab/PrefabArchetypeCache.h>
#include <Prefab/PrefabPlacementSupply.h>
#include <PrefabEditor/PrefabEditorArchetypes.h>

namespace rocks {

// Tryout World의 배치에 편집 중인 prefab을 쿠킹한 모양으로 대는 공급이다
// (Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.16절). 펼친 것이 쿠킹한 게임과 같다: EditorOnly
// 노드와 필드가 빠지고, 게임 코드의 SpawnPrefab과 같은 쿠킹 구성이다. 쿠킹 명령을 부르지 않고
// 디스크에도 쓰지 않는다. 저장하지 않은 prefab 편집도 들어간다. 플랫폼별 값은 Tryout의 레벨 본문과
// 같이 기본값이다.
//
// 배치는 편집 레벨의 것이므로 펼칠 때마다 사본을 쿠킹 원형에 맞춘다(Adapt). 쿠킹한 레벨에서 온
// 배치는 그대로 둔다. 쿠킹이 거부하는 낡은 override는 Warning을 남기고 나머지를 펼친다.
//
// 예(TryoutSession — 편집 레벨의 사본을 넣기 전에):
//   auto supply = UniquePtr<PrefabCookedSupply>::TryMake(allocator, allocator, packages);
//   if (!supply) { return Result<void>::Failure(supply.Error()); }
//   PrefabCookedSupply& cooked = *supply.Value();
//   auto used = world.GetSubsystem<PrefabSubsystem>()->UseSupply(Move(supply.Value()));
//
// 수명: allocator와 packages는 이 객체보다 오래 산다. packages와 World의 소유 스레드 전용이다.
class ROCKS_PREFABEDITOR_API PrefabCookedSupply final : public PrefabPlacementSupply {
public:
    PrefabCookedSupply(Allocator& allocator, EditorPackageSet& packages) noexcept;
    ~PrefabCookedSupply() override;

    PrefabCookedSupply(const PrefabCookedSupply&) = delete;
    PrefabCookedSupply& operator=(const PrefabCookedSupply&) = delete;

    ClassDefaultsConfiguration Configuration() const noexcept override;

    // World의 원형 캐시는 쓰지 않는다. AssetManager가 준 같은 prefab의 쿠킹 원형과 키가 다를 수
    // 있어 서로 밀어낸다. 오류: names가 packages의 이름 pool이 아님 InvalidArgument(Error 로그 —
    // prefab의 이름 값이 그 pool의 것이다).
    Result<void> Bind(PrefabArchetypeCache& cache, TypeRegistry& types,
                      NamePool* names) noexcept override;

    // 오류(failure 진단): Bind 전 WrongContext, prefab 열기와 해석의 오류, EditorOnly 규칙 위반
    // InvalidArgument(CookPrefabArchetype), 할당 실패.
    Result<PrefabPlacementSource> Resolve(AssetId asset,
                                          AssetDiagnostic* failure) noexcept override;

    // 오류(failure 진단): Resolve의 오류, 중첩 prefab이 빔 InvalidArgument
    // (PrefabOverridePathInvalid), 맞출 수 없는 배치(레벨 배치 쿠커와 같은 오류), 할당 실패.
    Result<void> Adapt(PrefabPlacement& placement, AssetDiagnostic* failure) noexcept override;

    bool AcceptsStaleOverrides() const noexcept override;

    // prefab을 펼치면 생길 수 있는 클래스를 out 끝에 더한다(중복될 수 있다). Tryout이 그 Sparks
    // 클래스의 에셋을 미리 올린다. 오류: Resolve와 같다.
    Result<void> AppendClassTypes(AssetId prefab, Array<TypeId>& out) noexcept;

private:
    // prefab 하나의 원형이다. 편집기 키가 달라지면 바꾼다.
    struct Source {
        explicit Source(Allocator& allocator) noexcept : classTypes(allocator) {
        }

        SharedPtr<const PrefabArchetype> editor;
        SharedPtr<const PrefabArchetype> cooked;
        ContentHash cookedKey{};
        Array<TypeId> classTypes;
    };

    // 돌려준 포인터는 다음 Find까지 유효하다.
    Result<const Source*> Find(AssetId prefab, AssetDiagnostic* failure) noexcept;
    Result<Source> Make(AssetId prefab, SharedPtr<const PrefabArchetype> editor,
                        AssetDiagnostic* failure) noexcept;

    Allocator& allocator_;
    EditorPackageSet& packages_;
    // Editor 구성 원형이다(Tryout의 타입으로 해석한다).
    PrefabArchetypeCache cache_;
    PrefabEditorArchetypes editor_;
    NamePool* names_ = nullptr;
    HashMap<Guid, Source> sources_;
};

} // namespace rocks
