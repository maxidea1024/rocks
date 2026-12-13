#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

// skinned 인스턴스의 skin 레코드다(Docs/Design/Renderer 38.5a절 RS12a, RenderBase 결정 R18).
// 렌더러가 프레임마다 장면의 skinned 행마다 레코드 하나를 RGBA32Float typed
// buffer(SceneResources::skinData)에 쓰고, 그리기는 머리 원소 번호를
// MeshDrawConstants::skinRecord로 받는다. 레코드: 머리 float4 하나(정수값 float — 현재 본 첫 원소,
// 이전 본 첫 원소, 본 수, morph 첫 원소 또는 SkinNoMorph; 비트 패턴은 typed fetch가 denormal로 지울
// 수 있어 쓰지 않는다 — 21.7절)와 현재 본 × 3, 이전 본 × 3 float4(행 벡터 4×3 affine의 열 셋)다.
// pose가 한 번도 오지 않은 행은 단위 행렬(bind pose)이다.
//
// 사용 예(렌더러 장면 기록):
//   Array<float> data(allocator);
//   Array<uint32> records(allocator);
//   if (BuildSkinRecords(scene, meshes, scene.LastFrame(), caps.limits.texelBufferElements, data,
//                        records)) { /* data를 올리고 records[행]을 그리기 상수로 */ }
//
// 스레드: 렌더 lane 전용이다.
namespace rocks::render {

class RenderScene;
class RenderMeshTable;

// 레코드 머리·본 하나의 float4 수, float4의 float 수, morph 없음 표지다.
inline constexpr uint32 SkinRecordHeaderElements = 1;
inline constexpr uint32 SkinRecordBoneElements = 3;
inline constexpr uint32 SkinRecordElementFloats = 4;
inline constexpr float SkinNoMorph = -1.0f;
// skinned가 아닌 행(또는 레코드를 쓰지 못한 행)의 records 값이다.
inline constexpr uint32 NoSkinRecord = 0xFFFF'FFFFu;

// scene의 살아 있는 skinned 행마다 레코드를 data(float — 원소마다 4개) 끝에 붙이고 records[행]에
// 머리 원소 번호를 둔다(records는 장면 행 수로 다시 채운다 — 다른 행은 NoSkinRecord). 이전 pose는
// frame에 pose 갱신이 있었던 행만 따로다(RenderScene::PreviousSkinBones). 원소 합이
// maxElements(texelBufferElements)를 넘으면 Unsupported(data·records는 비운다 — 호출자가 알린다).
// 오류: 할당 실패, Unsupported.
ROCKS_RENDERER_API Result<void> BuildSkinRecords(const RenderScene& scene,
                                                 const RenderMeshTable& meshes, uint64 frame,
                                                 uint64 maxElements, Array<float>& data,
                                                 Array<uint32>& records) noexcept;

} // namespace rocks::render
