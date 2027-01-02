#pragma once

#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks {

namespace plant {

// PlantProfile::radii의 수와 값의 범위다.
inline constexpr usize PlantProfileMinRadii = 3;
inline constexpr usize PlantProfileMaxRadii = 1024;
inline constexpr float PlantProfileMaxRadius = 10.0f;

} // namespace plant

// 줄기를 자른 면의 모양이다(Docs/Design/Foliage 20.2절 — UE
// UProceduralVegetationPlantProfileDataAsset). Plant Profile 노드가 읽어 Mesh Builder에 건다.
//
// 편집기 전용이다. 쿠킹에서 빠진다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(EditorOnly)
class ROCKS_PLANTGRAPH_API PlantProfile final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    // 둥근 모양으로 시작한다. 메모리가 모자라면 radii가 비었다.
    explicit PlantProfile([[maybe_unused]] Allocator& allocator) noexcept;

    // 리플렉션 검증 hook이다. 오류: radii의 수나 값이 범위를 벗어나면 InvalidArgument.
    static Result<void> Validate(const PlantProfile& profile) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 둘레에 고르게 놓은 반지름의 배수다. 첫 값은 가지의 위쪽이다. 사이는 닫힌 곡선으로 잇는다.
    ROCKS_PROPERTY(Edit, EditorOnly, Category = "Profile",
                   Help = "Radii evenly spaced around the trunk, as multiples of its radius. A "
                          "smooth closed curve goes through them.")
    Array<float> radii;
#endif
};

} // namespace rocks
