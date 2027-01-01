#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <ShaderCore/ShaderParameterTypes.h>

#if SANDBOX_POLYTE_BUILD
#include <PolyteData/PolytePageView.h>

namespace sandbox {

// 자기 시험에서 스킨 메시 인스턴스가 쓰는 자세다.
enum class PolyteTestPose : rocks::uint8 {
    // 본이 저마다 돌고 옮겨 가며, 이전 프레임과도 다르다.
    Moved,
    // 이번 프레임에 자세가 없다. 처음 모양 그대로 그려야 한다.
    None,
    Count
};

// PolyteTestShape::AddBones로 본을 붙인 메시를 움직이는 skin 자료다. 배치는 Renderer의
// SkinRecords.h다(Docs/Design/Polyte 8.5절). 자기 시험이 skin 버퍼로 올리고 CPU 기준에도 준다.
//
// 사용 예:
//   ok = skin.Fill() && AppendPolyteInstance(scene, linear, place, mesh);
//   PolyteTestSkin::Attach(scene, PolyteTestPose::Moved);
//   inputs.skin = ...skin.Values()를 올린 view...;
class PolyteTestSkin {
public:
    explicit PolyteTestSkin(rocks::Allocator& allocator) noexcept
        : values_(allocator), pages_(allocator), pageOf_(allocator) {
    }

    // 자세를 모두 적는다. 앞서 연 page는 잊는다. 거짓이면 할당 실패다.
    bool Fill() noexcept;

    rocks::Span<const rocks::shader::ShaderFloat4> Values() const noexcept {
        return values_.View();
    }

    // scene의 마지막 항목이 pose를 읽게 하고 상자를 움직인 메시가 드는 크기로 넓힌다.
    static void Attach(rocks::Array<rocks::shader::ShaderFloat4>& scene,
                       PolyteTestPose pose) noexcept;

    // Moved 자세로 움직인 표면의 점 local이 이전 프레임에 있던 자리다(둘 다 인스턴스 local, cm).
    // pages는 page 버퍼 전체, place는 보이는 목록의 cluster 자리, surface는 그 안의 삼각형이나
    // brick 번호다. 삼각형은 세 정점의 가중치가 같아야 한다(잎이 그렇다). 실패(깨진 page, 할당)하면
    // 거짓이다. attachment는 그 표면이 속한 붙임(번호 + 1, 0이면 없음)이고 table은 인스턴스의 붙임
    // 표다. 붙임의 표면은 정점이 아니라 붙임의 본을 따라간다.
    bool FindPrevious(rocks::Span<const rocks::uint32> pages, rocks::uint32 place,
                      rocks::uint32 surface, rocks::Span<const rocks::uint32> table,
                      rocks::uint32 attachment, rocks::Vec3d& local) noexcept;

private:
    const rocks::PolytePageView* FindPage(rocks::Span<const rocks::uint32> pages,
                                          rocks::uint32 unit, bool assembly) noexcept;

    rocks::Array<rocks::shader::ShaderFloat4> values_;
    // 연 page와, page 자리마다의 번호다. 여는 값이 비싸 다시 열지 않는다.
    rocks::Array<rocks::PolytePageView> pages_;
    rocks::HashMap<rocks::uint32, rocks::uint32> pageOf_;
};

} // namespace sandbox
#endif
