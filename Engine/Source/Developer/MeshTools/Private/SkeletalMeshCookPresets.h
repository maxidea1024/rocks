#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/ObjectHandle.h>

// 쿠킹하는 동안만 LOD 설정 에셋의 값을 메시에 둔다(Docs/Design/MeshAnimationAssets 6.9.3절 4).
namespace rocks::skeletal_mesh_cook {

// 메시에 옮겨 둔 값이 에셋보다 낡았어도 쿠킹 결과가 에셋을 따르게 한다. 메시의 원래 값은 이
// 객체가 갖고 있다가 Restore가 돌려놓는다.
//
// 사용 예:
//   CookPresets presets(context, mesh);
//   if (auto applied = presets.Apply(); !applied) { return applied; }
//   ... // 쿠킹
//   auto restored = presets.Restore();   // 성공·실패 모두 부른다
//
// 스레드: Registry 소유 스레드 전용이다.
class CookPresets {
public:
    CookPresets(CookContext& context, ObjectHandle mesh) noexcept;
    CookPresets(const CookPresets&) = delete;
    CookPresets& operator=(const CookPresets&) = delete;

    // 에셋이 없으면 아무것도 하지 않는다. 실패하면 메시는 전의 값이고 context.failure를 채운다.
    Result<void> Apply() noexcept;

    // Apply 전의 값으로 되돌린다. 할당하지 않는다. 바꾸지 않았으면 아무것도 하지 않는다. 실패하면
    // 메시에 에셋의 값이 남으므로 Error 로그로 알린다.
    Result<void> Restore() noexcept;

private:
    // Apply가 바꿀 수 있는 천 하나의 값이다. 섹션을 다시 묶으면 바뀐다.
    struct ClothValues {
        explicit ClothValues(Allocator& allocator) noexcept : lodMap(allocator) {
        }

        Array<int32> lodMap;
        int32 referenceBoneIndex = 0;
    };

    // Apply가 바꿀 수 있는 메시 값이다.
    struct Values {
        explicit Values(Allocator& allocator) noexcept
            : sourceLods(allocator), sectionInfo(allocator), minLod(allocator), cloths(allocator) {
        }

        Array<SkeletalMeshSourceLod> sourceLods;
        Array<MeshSectionInfoEntry> sectionInfo;
        PerPlatformInt32 minLod;
        Array<ClothValues> cloths;
    };

    Result<void> ApplyValues(ObjectHandle settings) noexcept;
    Result<void> Copy(const SkeletalMesh& mesh) noexcept;
    void Swap(SkeletalMesh& mesh) noexcept;

    CookContext& context_;
    ObjectHandle mesh_{};
    Values values_;
    // values_가 메시의 원래 값인지다.
    bool swapped_ = false;
};

} // namespace rocks::skeletal_mesh_cook
