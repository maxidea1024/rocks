#pragma once

#include <Base/Types.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Renderer/VirtualTexturePage.h>
#include <Renderer/VirtualTextureProducer.h>

namespace rocks::render {

// 볼륨의 축을 따라 cm로 잰 공간이다(Docs/Design/VirtualTexture 6.1절). 원점은 U, V와 깊이가 모두
// 0인 볼륨의 모서리이고, X는 U가, Y는 V가 커지는 쪽이며 Z는 그림을 내려다보는 쪽이다. 페이지마다
// 그릴 물체를 고를 때와 페이지의 카메라를 만들 때 쓴다.
//
// 사용 예:
//   const RuntimeVirtualTextureSpace space(surface.shape.localToWorld);
//   const Box<double> page = space.PageBox(surface.shape.tiles, layout, target.page);
//   const bool drawn = RuntimeVirtualTextureSpace::Overlaps(page, space.ToLocal(bounds));
struct ROCKS_RENDERER_API RuntimeVirtualTextureSpace {
    // localToWorld는 볼륨의 [0, 1]³ 상자 → 세계다. 배율이 음수인 축은 뒤집는다.
    explicit RuntimeVirtualTextureSpace(const Transform& localToWorld) noexcept;

    Vec3d ToLocal(const Vec3d& world) const noexcept;

    // 세계 축의 상자를 감싸는 이 공간의 상자다.
    Box<double> ToLocal(const BoxSphereBounds<double>& world) const noexcept;

    Vec3d ToWorld(const Vec3d& local) const noexcept;

    // 테두리까지 그리는 페이지의 범위다. 깊이는 볼륨 전체다. tiles는 level 0의 타일 수다.
    // 정사각형이 아닌 볼륨의 거친 level에서는 볼륨 밖까지 나간다.
    Box<double> PageBox(IntVec2 tiles, const VirtualTexturePoolLayout& layout,
                        const VirtualTexturePage& page) const noexcept;

    // 닿기만 해도 겹친 것으로 본다.
    static bool Overlaps(const Box<double>& left, const Box<double>& right) noexcept;

    Vec3d origin;
    // 세계에서 본 X, Y, Z 축이다(단위 길이).
    Vec3d axes[3];
    // 볼륨의 크기(cm)다. 음수가 아니다.
    Vec3d size;
    // 축 셋이 왼손 좌표계를 이루지 않는다. 그리는 면의 앞뒤가 바뀐다.
    bool isMirrored = false;
};

} // namespace rocks::render
