// device Z → view 깊이다(UE ConvertFromDeviceZ — View.invDeviceZToWorldZTransform: 깊이 = z·x + y + 1 / (z·z' − w)).
// 원근·직교 모두 이 식 하나다(변환 값이 투영을 담는다 — Renderer 21.6.1절). CPU 짝은 Renderer
// ConvertFromDeviceZ(RenderView.h)다.
#pragma once

#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"

float ConvertFromDeviceZ(float deviceZ) {
    return deviceZ * invDeviceZToWorldZTransform.x + invDeviceZToWorldZTransform.y +
           1.0 / (deviceZ * invDeviceZToWorldZTransform.z - invDeviceZToWorldZTransform.w);
}

// view 깊이 → device Z다(UE ConvertToDeviceZ — Common.ush:1354): 직교(viewToClip._44 ≥ 1)는 깊이 ·
// M22 + M32, 원근은 1 / ((깊이 + w) · z')다.
float ConvertToDeviceZ(float sceneDepth) {
    return viewToClip[3][3] >= 1.0 ? sceneDepth * viewToClip[2][2] + viewToClip[3][2]
                                   : 1.0 / ((sceneDepth + invDeviceZToWorldZTransform.w) * invDeviceZToWorldZTransform.z);
}
