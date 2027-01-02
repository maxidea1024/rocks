// Polyte culling CS들이 함께 쓰는 자원과 함수다(Docs/Design/Polyte 5.2–5.4절, UE NaniteCullingCommon.ush). 파라미터
// 묶음은 PolyteCullParameters이고 버퍼의 배치는 Shared/PolyteCullLayout.h다.
//
// root 상수 PolyteCull: polyteControl = (단계 PolyteCullAll·Main·Post, 인스턴스 후보 수(가상 그림자는 구간을 묶은
// 것의 수), 만들 인자의 종류, 0이면 첫 구간),
// polyteCapacity = (노드 목록, cluster 후보 목록, 보이는 cluster 목록의 항목 수, 적을 수 있는 page 요청 번호의
// 수)이다.
//
// POLYTE_VIRTUAL_SHADOWS면 가상 그림자의 view(맵과 mip의 짝 — Docs/Design/VirtualShadows 5.2절)를 고른다. 후보는
// 인스턴스의 구간이고(PolyteMapRunViewBits), 상자는 그릴 페이지와의 겹침까지 본다. 단계가 PolyteCullAll이 아니면 polyteHzb는 페이지마다의
// HZB(11장)다. polyteShadowPool = (풀의 가로 페이지 수, 지금까지 올라온 Polyte page의 번호(0이면 더 자세한 단계를
// 기다리는 페이지를 적지 않는다), 보류할 수 있는 인스턴스의 수, 1이면 변위가 사라진 cluster를 가려낸다)이다. 뒤의 둘은 다른
// view에서도 쓴다.
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Private/Common/ComputeDispatch.rsh"
#include "/Engine/Private/Scene/HzbOcclusion.rsh"
#include "/Engine/Shared/GpuSceneLayout.h"
#include "/Engine/Shared/PolyteCullLayout.h"
#include "/Engine/Shared/PolyteLayout.h"
#include "/Engine/Generated/RendererShaders/PolyteCullConstants.rsh"
#include "/Engine/Generated/RendererShaders/PolyteCullParameters.rsh"
#include "/Engine/Private/Polyte/PolyteAttachment.rsh"
#include "/Engine/Private/Polyte/PolyteCullBend.rsh"
#include "/Engine/Private/Polyte/PolyteSkin.rsh"
#if POLYTE_VIRTUAL_SHADOWS
#include "/Engine/Private/Polyte/PolyteWindow.rsh"
#include "/Engine/Private/VirtualShadow/VirtualShadowOcclusion.rsh"
#endif

// 안쪽 칸을 비교할 때 투영 배율에 곱한다. 안쪽 칸의 구는 잎의 구를 감싸지만 반올림 때문에 잎만 통과하는 일이 없어야 한다.
static const float PolyteInteriorScale = 1.0 - 1.0 / 1024.0;
// 최소 축 배율의 아래 한계다. 뿌리의 무한대 오차에 0을 곱하면 NaN이 된다.
static const float PolyteMinAxisScale = 1.0e-20;

// 목록의 항목 하나다. target은 노드 번호와 자식 bit, 또는 cluster 자리다.
struct PolyteItem {
    uint row;
    uint target;
    uint view;
    // 붙임 번호 + 1이다(0이면 붙임에 속하지 않는다).
    uint attachment;
};

struct PolyteView {
    uint flags;
    float nearPlane;
    // 오차(cm)와 모서리 길이(cm)를 투영 배율과 비교하는 값으로 바꾼다.
    float lodScale;
    float hardwareScale;
    float3 forward;
};

// 상자 하나의 판정이다.
struct PolyteBoxTest {
    bool visible;
    // 보이는 자리에 있지만 HZB보다 뒤에 있다.
    bool occluded;
    // 가려졌지만 지난 HZB로 본 답이다. Post가 다시 본다.
    bool deferred;
    bool crossesNear;
#if POLYTE_VIRTUAL_SHADOWS
    // 그릴 페이지의 범위다(VirtualShadowOverlap::pages).
    uint4 pages;
#endif
};

bool PolyteIsPost() {
    return PolyteCull.polyteControl.x == PolyteCullPost;
}

PolyteView LoadPolyteView(uint view) {
    const uint base = view * PolyteViewFloat4Count;
    const float4 high = polyteViews[base + PolyteViewCameraHigh];
    const float4 forward = polyteViews[base + PolyteViewForward];
    PolyteView result;
    result.flags = (uint)forward.w;
    result.nearPlane = high.w;
    result.lodScale = polyteViews[base + PolyteViewCameraLow].w;
    result.hardwareScale = polyteViews[base + PolyteViewPreviousCameraHigh].w;
    result.forward = forward.xyz;
    return result;
}

HzbCamera LoadPolyteCamera(uint view, uint flags, bool previous) {
    const uint base = view * PolyteViewFloat4Count;
    const uint clip = base + (previous ? PolyteViewPreviousClip : PolyteViewClip);
    const float4 sizes = polyteViews[base + (previous ? PolyteViewPreviousSizes : PolyteViewSizes)];
    const float4 projection = polyteViews[base + PolyteViewProjection];
    const float4 mips = polyteViews[base + PolyteViewMips];
    HzbCamera camera;
    camera.translatedToClip =
        float4x4(polyteViews[clip], polyteViews[clip + 1u], polyteViews[clip + 2u], polyteViews[clip + 3u]);
    camera.positionHigh = polyteViews[base + (previous ? PolyteViewPreviousCameraHigh : PolyteViewCameraHigh)].xyz;
    camera.positionLow = polyteViews[base + (previous ? PolyteViewPreviousCameraLow : PolyteViewCameraLow)].xyz;
    camera.projection = previous ? projection.zw : projection.xy;
    camera.ortho = (flags & PolyteViewOrtho) != 0u;
    camera.nearClip = (flags & PolyteViewNoNearClip) == 0u;
    camera.viewSize = int2(sizes.xy);
    camera.hzbSize = int2(sizes.zw);
    camera.hzbMips = (uint)(previous ? mips.y : mips.x);
    return camera;
}

HzbObject LoadPolyteObject(uint row, bool previous) {
    const uint base = row * GpuSceneInstanceFloat4Count;
    const uint columns = base + (previous ? GpuScenePreviousMatrixFloat4 : GpuSceneCurrentMatrixFloat4);
    HzbObject object;
    object.positionHigh =
        polyteScene[base + (previous ? GpuScenePreviousPositionFloat4 : GpuSceneCurrentPositionFloat4)].xyz;
    object.column0 = polyteScene[columns];
    object.column1 = polyteScene[columns + 1u];
    object.column2 = polyteScene[columns + 2u];
    return object;
}

// 1 cm의 거리를 1로 본 투영 배율이다: LOD 구 안에서 가장 작은 값이다(UE GetProjectedEdgeScales의 min). 노드와
// cluster가 같은 구에 같은 값을 얻어야 하므로 모두 precise다. 직교 투영은 1이다.
float PolyteProjectedScale(PolyteView view, HzbObject object, HzbCamera camera, float maxAxisScale, float4 sphere) {
    precise float result = 1.0;
    if ((view.flags & PolyteViewOrtho) == 0u) {
        precise const float4 homogeneous = float4(sphere.xyz, 1.0);
        precise const float3 relative = float3(dot(homogeneous, object.column0), dot(homogeneous, object.column1),
                                               dot(homogeneous, object.column2));
        precise const float3 center =
            (object.positionHigh - camera.positionHigh) + (relative - camera.positionLow);
        precise const float radius = sphere.w * maxAxisScale;
        const float nearest = view.nearPlane;
        precise const float distanceSquared = dot(center, center);
        precise const float z = dot(view.forward, center);
        precise const float x = sqrt(max(distanceSquared - z * z, 0.0));
        // 카메라에서 구에 그은 접선의 길이다. 음수면 카메라가 구 안에 있다.
        precise const float tangentSquared = distanceSquared - radius * radius;
        precise const float tangentLength = sqrt(max(tangentSquared, 0.0));
        // 축에서 가장 먼 접선의 cos이다.
        precise float cosine = (tangentLength * z - radius * x) / max(distanceSquared, 1.0e-20);
        if (tangentSquared < 0.0 || cosine * tangentLength < nearest) {
            // 접점이 가까운 평면 앞에 있다: 구와 평면이 만나는 원의 먼 끝을 본다.
            precise const float height = nearest - z;
            precise const float edge = x + sqrt(max(radius * radius - height * height, 0.0));
            cosine = nearest / sqrt(edge * edge + nearest * nearest);
        }

        precise const float smallest = max(z - radius, nearest) * cosine;
        result = z + radius > nearest ? smallest : 0.0;
    }

    return result;
}

// 움직이지 않는 상자다.
PolyteSkinnedBox PolyteRigidBox(float3 center, float3 extent) {
    PolyteSkinnedBox box;
    box.center = center;
    box.extent = extent;
    box.stretch = 1.0;
    box.spread = 0.0;
    return box;
}

// 본 목록이 없는(16개를 넘은) 칸과 cluster가 쓰는 인스턴스의 상자다. 늘어난 길이를 알 수 없으므로 하드웨어 래스터로 보낸다.
PolyteSkinnedBox PolyteWholeInstanceBox(uint row) {
    const uint base = row * GpuSceneInstanceFloat4Count;
    PolyteSkinnedBox box = PolyteRigidBox(polyteScene[base + GpuSceneBoundsCenterFloat4].xyz,
                                          polyteScene[base + GpuSceneBoundsExtentFloat4].xyz);
    box.spread = 1.0e30;
    return box;
}

// 상자를 휘고, 행의 여유(WPO와 머티리얼 변위가 옮기는 길이, cm)만큼 늘린다(Renderer 53.5절, Polyte 9.5절).
void PadPolyteBox(uint row, HzbObject object, PolyteCullBend bend, inout float3 center, inout float3 extent) {
    BendPolyteBox(bend, center, extent);
    extent += HzbLocalPad(HzbAxisScale(object),
                          polyteScene[row * GpuSceneInstanceFloat4Count + GpuSceneBoundsPadFloat4].x);
}

#if POLYTE_VIRTUAL_SHADOWS
// view가 그리는 맵과 mip이다.
struct PolyteShadowView {
    uint map;
    uint mip;
    VirtualShadowPageMap data;
};

PolyteShadowView LoadPolyteShadowView(uint view) {
    const uint word = (uint)polyteViews[view * PolyteViewFloat4Count + PolyteViewPreviousCameraLow].w;
    PolyteShadowView result;
    result.map = word / PolyteViewMapScale;
    result.mip = word % PolyteViewMapScale;
    result.data = LoadVirtualShadowMap(result.map);
    return result;
}
#endif

#if POLYTE_VIRTUAL_SHADOWS
// 가려져 버린 것을 센다. counter는 PolyteStateHidden*다.
void CountPolyteHidden(uint counter) {
    polyteState.InterlockedAdd(counter * 4u, 1u);
}
#endif

// 메시 local 상자를 bend로 휘어 현재 화면과 HZB로 본다(UE FBoxCull FrustumHZB). 이미 휜 상자는 NoPolyteCullBend를 준다.
// item.row에 늘 보임 플래그가 있으면 늘 보인다. standsStill은 표면이 제자리에 있어 상자를 믿어도 된다는 뜻이다(5.7.4절).
// 그러면 플래그가 있어도 화면과 페이지를 벗어난 것을 버리고, 가까운 면도 상자로 본다.
PolyteBoxTest TestPolyteBox(PolyteItem item, PolyteView view, HzbObject object, HzbCamera camera,
                            PolyteCullBend bend, float3 boxCenter, float3 boxExtent, bool standsStill) {
    const uint row = item.row & PolyteRowMask;
    const bool exempt = (item.row & PolyteAlwaysVisible) != 0u;
    const bool always = exempt && !standsStill;
    float3 center = boxCenter;
    float3 extent = boxExtent;
    PadPolyteBox(row, object, bend, center, extent);
    const HzbBox box = HzbProjectBox(object, camera, center, extent);
    PolyteBoxTest result;
    result.occluded = false;
    result.deferred = false;
    result.crossesNear = always || box.crossesNear;
#if POLYTE_VIRTUAL_SHADOWS
    const PolyteShadowView shadow = LoadPolyteShadowView(item.view);
    // 그림자에서 늘 보이는 까닭은 한도가 없는 WPO뿐이다(VirtualShadows 9.7절).
    const uint shadowRow = standsStill ? item.row & ~PolyteAlwaysVisible : item.row;
    const VirtualShadowOverlap overlap =
        FindVirtualShadowBoxOverlap(shadowRow, shadow.map, shadow.data, shadow.mip, box);
    result.visible = overlap.visible;
    result.pages = overlap.pages;
    if (overlap.visible && PolyteCull.polyteControl.x != PolyteCullAll) {
        const uint answer =
            FindVirtualShadowOcclusion(polyteHzb, shadowRow, shadow.map, shadow.data, shadow.mip, box, overlap.pages,
                                       PolyteIsPost(), PolyteCull.polyteShadowPool.x);
        result.occluded = answer != VirtualShadowSeen;
        result.deferred = answer == VirtualShadowDeferred;
    }
#else
    const HzbRect rect = HzbRectOf(box, camera.viewSize);
    result.visible = always || (box.between && !box.outside && rect.coversPixel);
    const uint phase = PolyteCull.polyteControl.x;
    // 가림 시험을 빼는 까닭은 WPO 말고도 있다(Renderer 53.5절).
    if (result.visible && !exempt) {
        if (phase == PolyteCullPost) {
            result.occluded =
                !box.crossesNear && !HzbRectVisible(polyteHzb, rect, camera.hzbSize, camera.hzbMips);
        } else if (phase == PolyteCullMain && (view.flags & PolyteViewOcclusion) != 0u) {
            const HzbCamera previousCamera = LoadPolyteCamera(item.view, view.flags, true);
            const HzbObject previousObject = LoadPolyteObject(row, true);
            float3 previousCenter = center;
            float3 previousExtent = extent;
            if (bend.deform.bends) {
                previousCenter = boxCenter;
                previousExtent = boxExtent;
                PadPolyteBox(row, object, LoadPolyteCullBend(row, true), previousCenter, previousExtent);
            }

            const HzbBox previousBox =
                HzbProjectBox(previousObject, previousCamera, previousCenter, previousExtent);
            // 이전 화면의 옆으로 벗어난 상자는 가장자리로 눌러서 본다. 틀리면 Post가 되살린다.
            const HzbRect previousRect = HzbRectOf(previousBox, previousCamera.viewSize);
            result.occluded = previousBox.between && !previousBox.crossesNear &&
                              !HzbRectVisible(polyteHzb, previousRect, previousCamera.hzbSize, previousCamera.hzbMips);
            result.deferred = result.occluded;
        }
    }
#endif

    return result;
}

// 목록의 앞(Main)이나 뒤(Post)에서 세어 at번째 항목의 byte 자리다.
uint PolyteItemOffset(uint at, uint capacity, bool fromBack) {
    return (fromBack ? capacity - 1u - at : at) * (PolyteItemWords * 4u);
}

PolyteItem DecodePolyteItem(uint3 words) {
    PolyteItem item;
    item.row = words.x;
    item.target = words.y;
    item.view = words.z & PolyteItemViewMask;
    item.attachment = (words.z >> PolyteItemAttachmentShift) & PolyteItemAttachmentMask;
    return item;
}

// DecodePolyteItem이 푸는 word 셋이다. target은 item의 것 대신 적는 값이다.
uint3 EncodePolyteItem(PolyteItem item, uint target) {
    return uint3(item.row, target, item.view | (item.attachment << PolyteItemAttachmentShift));
}

// 노드 하나를 넣는다. 자리가 없으면 버린다(합계 카운터가 용량을 넘어 CPU가 안다).
void PushPolyteNode(PolyteItem item, bool toPost) {
    const uint capacity = PolyteCull.polyteCapacity.x;
    uint total = 0u;
    polyteState.InterlockedAdd(PolyteStateNodes * 4u, 1u, total);
    if (total < capacity) {
        uint at = 0u;
        polyteState.InterlockedAdd((toPost ? PolyteStatePostNodes : PolyteStateMainNodes) * 4u, 1u, at);
        polyteNodes.Store3(PolyteItemOffset(at, capacity, toPost), EncodePolyteItem(item, item.target));
    }
}

// item.target부터 이어진 cluster count개를 후보로 넣는다.
void PushPolyteClusters(PolyteItem item, uint count, bool toPost) {
    const uint capacity = PolyteCull.polyteCapacity.y;
    uint total = 0u;
    polyteState.InterlockedAdd(PolyteStateClusters * 4u, count, total);
    const uint accepted = min(count, capacity - min(total, capacity));
    if (accepted != 0u) {
        uint first = 0u;
        polyteState.InterlockedAdd((toPost ? PolyteStatePostClusters : PolyteStateMainClusters) * 4u, accepted, first);
        [loop]
        for (uint index = 0u; index < accepted; ++index) {
            polyteClusters.Store3(PolyteItemOffset(first + index, capacity, toPost),
                                  EncodePolyteItem(item, item.target + index));
        }
    }
}
