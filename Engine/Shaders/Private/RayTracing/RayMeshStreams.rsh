// 메시의 정점 stream을 raw 버퍼에서 읽어 입력 조립이 주는 것과 같은 정점 속성을 만든다(Docs/Design/RayScene 4.7절).
// 머티리얼 compute 셰이더(RayVertexDeform.rsf, RayOpacity.rsf, RayHitSurface.rsf)가 함께 쓴다. 지형(4.8절)은 정점 버퍼가
// 없고 정점 번호에서 격자 좌표를 구한다.
//
// include하기 전에 정점 입력을 include하고 다음을 정의한다:
//   uint4 LoadRayMeshRecord(uint number)  이 dispatch의 레코드다.
//   RAY_MESH_FIRST_STREAM                 레코드 안에서 stream 칸이 시작하는 자리다(EncodeRayDeformStreams의 여섯).
// 버퍼는 rayDeformVertices(raw)다.
//
// 사용 예:
//   const VertexInputAttributes input = LoadRayMeshAttributes(vertex);
#pragma once

#include "/Engine/Shared/RaySceneLayout.h"

#if VERTEX_INPUT_TERRAIN
// 격자의 정점은 subY → subX → y → x 순서다(BuildTerrainRayGrid).
VertexInputAttributes LoadRayMeshAttributes(uint vertex) {
    const uint4 grid = LoadRayMeshRecord(RAY_MESH_FIRST_STREAM);
    const uint side = grid.x;
    const uint subsection = vertex / (side * side);
    const uint inside = vertex - subsection * side * side;
    VertexInputAttributes input = (VertexInputAttributes)0;
    input.position = uint4(inside % side, inside / side, subsection % grid.y, subsection / grid.y);
    return input;
}

// 격자가 화면의 지형 LOD보다 거친 정도다.
float LoadRayMeshTerrainLodBias() {
    return float(LoadRayMeshRecord(RAY_MESH_FIRST_STREAM).z);
}
#else

// location의 (첫 byte, stride | 형식 << 16)이다.
uint2 LoadRayMeshStream(uint location) {
    const uint4 pair = LoadRayMeshRecord(RAY_MESH_FIRST_STREAM + location / 2u);
    return (location & 1u) != 0u ? pair.zw : pair.xy;
}

float SignedNormalized(uint bits, uint width) {
    const int extended = int(bits << (32u - width)) >> int(32u - width);
    return max(float(extended) / float((1u << (width - 1u)) - 1u), -1.0);
}

uint4 UnpackBytes(uint word) {
    return uint4(word & 0xFFu, (word >> 8u) & 0xFFu, (word >> 16u) & 0xFFu, word >> 24u);
}

uint4 UnpackShorts(uint2 words) {
    return uint4(words.x & 0xFFFFu, words.x >> 16u, words.y & 0xFFFFu, words.y >> 16u);
}

// 입력 조립이 주는 값과 같다: 없는 성분은 (0, 0, 0, 1)이다. stream이 없으면 missing이다.
float4 LoadRayMeshFloats(uint location, uint vertex, float4 missing) {
    const uint2 stream = LoadRayMeshStream(location);
    const uint format = stream.y >> 16u;
    const uint address = stream.x + vertex * (stream.y & 0xFFFFu);
    float4 value = missing;
    if (format == RayDeformFormatFloat3) {
        value = float4(asfloat(rayDeformVertices.Load3(address)), 1.0);
    } else if (format == RayDeformFormatFloat4) {
        value = asfloat(rayDeformVertices.Load4(address));
    } else if (format == RayDeformFormatFloat2) {
        value = float4(asfloat(rayDeformVertices.Load2(address)), 0.0, 1.0);
    } else if (format == RayDeformFormatHalf2) {
        const uint word = rayDeformVertices.Load(address);
        value = float4(f16tof32(word & 0xFFFFu), f16tof32(word >> 16u), 0.0, 1.0);
    } else if (format == RayDeformFormatHalf4) {
        value = f16tof32(UnpackShorts(rayDeformVertices.Load2(address)));
    } else if (format == RayDeformFormatByte4Snorm) {
        const uint4 bytes = UnpackBytes(rayDeformVertices.Load(address));
        value = float4(SignedNormalized(bytes.x, 8u), SignedNormalized(bytes.y, 8u), SignedNormalized(bytes.z, 8u),
                       SignedNormalized(bytes.w, 8u));
    } else if (format == RayDeformFormatShort4Snorm) {
        const uint4 shorts = UnpackShorts(rayDeformVertices.Load2(address));
        value = float4(SignedNormalized(shorts.x, 16u), SignedNormalized(shorts.y, 16u),
                       SignedNormalized(shorts.z, 16u), SignedNormalized(shorts.w, 16u));
    } else if (format == RayDeformFormatUByte4Unorm) {
        value = float4(UnpackBytes(rayDeformVertices.Load(address))) / 255.0;
    } else if (format == RayDeformFormatBgra8Unorm) {
        value = (float4(UnpackBytes(rayDeformVertices.Load(address))) / 255.0).zyxw;
    } else if (format == RayDeformFormatUShort4Unorm) {
        value = float4(UnpackShorts(rayDeformVertices.Load2(address))) / 65535.0;
    }

    return value;
}

// 정수 속성(영향 번호)이다. stream이 없으면 0이다.
uint4 LoadRayMeshIntegers(uint location, uint vertex) {
    const uint2 stream = LoadRayMeshStream(location);
    const uint format = stream.y >> 16u;
    const uint address = stream.x + vertex * (stream.y & 0xFFFFu);
    uint4 value = uint4(0u, 0u, 0u, 0u);
    if (format == RayDeformFormatUByte4) {
        value = UnpackBytes(rayDeformVertices.Load(address));
    } else if (format == RayDeformFormatUShort4) {
        value = UnpackShorts(rayDeformVertices.Load2(address));
    }

    return value;
}

// 정점 하나의 속성이다. location 번호는 StaticMeshVertexFetch.rsh의 ATTRIBUTE 번호다.
VertexInputAttributes LoadRayMeshAttributes(uint vertex) {
    const float4 zero = float4(0.0, 0.0, 0.0, 0.0);
    VertexInputAttributes input = (VertexInputAttributes)0;
    input.position = LoadRayMeshFloats(0u, vertex, zero).xyz;
    input.tangent = LoadRayMeshFloats(1u, vertex, float4(1.0, 0.0, 0.0, 1.0));
    input.normal = LoadRayMeshFloats(2u, vertex, float4(0.0, 0.0, 1.0, 1.0));
#if STATIC_MESH_TEXCOORD_PAIRS > 0
    input.texCoords0 = LoadRayMeshFloats(3u, vertex, zero);
#endif
#if STATIC_MESH_TEXCOORD_PAIRS > 1
    input.texCoords1 = LoadRayMeshFloats(4u, vertex, zero);
#endif
#if STATIC_MESH_TEXCOORD_PAIRS > 2
    input.texCoords2 = LoadRayMeshFloats(5u, vertex, zero);
#endif
#if STATIC_MESH_TEXCOORD_PAIRS > 3
    input.texCoords3 = LoadRayMeshFloats(6u, vertex, zero);
#endif
    input.color = LoadRayMeshFloats(7u, vertex, float4(1.0, 1.0, 1.0, 1.0));
#if STATIC_MESH_SKINNED
    input.boneIndices = LoadRayMeshIntegers(8u, vertex);
    input.boneWeights = LoadRayMeshFloats(9u, vertex, zero);
    input.boneIndicesExtra = LoadRayMeshIntegers(10u, vertex);
    input.boneWeightsExtra = LoadRayMeshFloats(11u, vertex, zero);
#endif
#if STATIC_MESH_MORPH || STATIC_MESH_CLOTH
    input.vertexId = vertex;
#endif
    return input;
}
#endif
