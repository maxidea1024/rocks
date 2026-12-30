// 메시 velocity pass가 쓰는 화소 표시다(Docs/Design/Renderer 54.1절 5). MeshDraw가 있는 pass만 include한다.
#pragma once

#include "/Engine/Private/BasePass/VelocityEncoding.rsh"

float MeshDrawVelocityFlags() {
    return (MeshDraw.drawFlags & MESH_DRAW_FLAG_PIXEL_ANIMATION) != 0u ? VelocityPixelAnimation : 0.0;
}
