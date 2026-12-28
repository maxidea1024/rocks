#pragma once

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <World/Physics/TriangleMaterialMask.h>
#include <World/Physics/TriangleUvData.h>

namespace rocks {

class ComponentAssetLoader;
class ObjectRegistry;

// 마스크를 읽을 자리다.
struct MeshSlotMaskContext {
    // 에셋 Registry다(소유 스레드, 로드 통지의 에셋 범위 안).
    ObjectRegistry& registry;
    // 마스크 에셋마다의 텍셀을 나누는 loader다.
    ComponentAssetLoader& loader;
    // 만든 값의 할당기다(loader의 할당기).
    Allocator& allocator;
    // 진단에 적을 에셋과 분류다. 메시 슬롯이면 메시, override면 머티리얼이다.
    const LogCategory& category;
    AssetId asset;
};

// 머티리얼(hard 참조 handle)의 물리 재질 마스크를 읽는다(Docs/Design/PhysicsModule 14.8절).
// material이 null이거나 마스크나 색 칸이 없으면 null이다. 마스크를 읽지 못하면 Warning을 남기고
// null이다. 읽지 못한 색 칸은 Warning을 남기고 비운다.
SharedPtr<const TriangleMaterialMask> ReadMeshSlotMaterialMask(const MeshSlotMaskContext& context,
                                                               ObjectHandle material) noexcept;

// 메시의 UV로 마스크를 쓸 수 있는지다. uvs가 null이면 거짓이다.
bool HasMaskUvs(const TriangleMaterialMask& mask, const TriangleUvData* uvs) noexcept;

// 메시에 마스크의 UV가 없음을 알린다. mesh는 그 메시이고 slot은 머티리얼 슬롯이다.
void WarnMissingMaskUvs(const LogCategory& category, AssetId mesh, usize slot,
                        const TriangleMaterialMask& mask, const TriangleUvData* uvs) noexcept;

} // namespace rocks
