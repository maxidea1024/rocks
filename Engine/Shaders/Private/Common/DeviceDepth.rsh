// device Z → view 깊이다(UE ConvertFromDeviceZ — View.invDeviceZToWorldZTransform: 깊이 = z·x + y + 1 / (z·z' − w)).
// 원근·직교 모두 이 식 하나다(변환 값이 투영을 담는다 — Renderer 21.6.1절). CPU 짝은 Renderer
// ConvertFromDeviceZ(RenderView.h)다.
#pragma once

#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"

float ConvertFromDeviceZ(float deviceZ) {
    return deviceZ * invDeviceZToWorldZTransform.x + invDeviceZToWorldZTransform.y +
           1.0 / (deviceZ * invDeviceZToWorldZTransform.z - invDeviceZToWorldZTransform.w);
}
