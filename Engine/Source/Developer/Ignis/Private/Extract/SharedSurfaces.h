#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks {

struct BakeInstance;
struct BakeScene;

} // namespace rocks

namespace rocks::bake_extract {

struct ExtractState;

// 저장한 인스턴스(식생)가 표면을 나눠 쓸 대표를 고른다(Docs/Design/Ignis 14.8.11절 "표면").
// 메시와 섹션마다의 머티리얼이 같은 것끼리 장면 순서로 첫 인스턴스의 표면을 쓴다. 하늘 전용과
// 아닌 것은 나누지 않는다: 하늘 전용은 장면을 내보내기 전에 빠진다.
//
// 예(장면 순서로, 인스턴스를 장면에 넣기 바로 앞에):
//   auto owner = surfaces.OwnerOf(record.component, instance);
//   instance.surfaceInstance = owner.Value();
class SharedSurfaces {
public:
    // state의 번역과 scene의 메시는 정해져 있어야 한다.
    SharedSurfaces(ExtractState& state, const BakeScene& scene) noexcept;

    SharedSurfaces(const SharedSurfaces&) = delete;
    SharedSurfaces& operator=(const SharedSurfaces&) = delete;

    // 자리를 잡는다. 한 번 부른다. 오류: 할당 실패.
    Result<void> Start() noexcept;

    // scene에 다음으로 들어갈 instance가 표면을 빌릴 인스턴스의 번호다. 자기 표면을 쓰면
    // BakeOwnSurface다. component는 ExtractState::meshComponents 번호이고, instance의 메시와
    // 머티리얼은 채워져 있어야 한다. 빌리면서 대표의 자리 값으로 굳는 머티리얼마다 IGN047을 한 번
    // 낸다. 오류: 할당 실패.
    Result<uint32> OwnerOf(uint32 component, const BakeInstance& instance) noexcept;

private:
    struct Surface {
        // 대표의 장면 번호와 첫 머티리얼의 자리다.
        uint32 instance = 0;
        uint32 firstMaterial = 0;
        bool isSkyOnly = false;
        bool isBorrowed = false;
        // 같은 메시의 다음 표면이다.
        uint32 next = 0;
    };

    // instance와 같은 표면이다. 없으면 새로 만들고 isNew를 참으로 한다.
    Result<uint32> Find(const BakeInstance& instance, bool isSkyOnly, bool& isNew) noexcept;
    bool HasSameMaterials(const Surface& surface, const BakeInstance& instance) const noexcept;
    Result<void> ReportBorrowed(const Surface& surface, uint32 sections) noexcept;

    ExtractState& state_;
    const BakeScene& scene_;
    Array<Surface> surfaces_;
    // 메시마다 첫 표면, 컴포넌트마다 정한 표면이다.
    Array<uint32> meshSurfaces_;
    Array<uint32> componentSurfaces_;
    // 머티리얼 조합마다 IGN047을 냈는지다.
    Array<uint8> isReported_;
};

} // namespace rocks::bake_extract
