#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Material/MaterialBase.h>
#include <MeshSource/MeshSource.h>
#include <Object/SoftObjectRef.h>

// 내보낼 메시의 내용이다(Docs/Design/Foliage 19.3절). 에셋을 만지지 않는다.
namespace rocks::plant {

struct PlantExportBone {
    static constexpr uint32 None = NumericLimits<uint32>::Max();

    explicit PlantExportBone(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    // 자기보다 작은 색인이다. 뿌리 본이면 None이다.
    uint32 parent = None;
    // 부모를 기준으로 한 자세다.
    Transform pose;
};

struct PlantExportSlot {
    explicit PlantExportSlot(Allocator& allocator) noexcept : name(allocator), material(allocator) {
    }

    // 대소문자를 가리지 않고도 겹치지 않는다.
    String name;
    // 빈 것일 수 있다.
    SoftObjectRef<MaterialBase> material;
};

// 조립 메시의 부품이다.
struct PlantExportPart {
    explicit PlantExportPart(Allocator& allocator) noexcept : slots(allocator) {
    }

    // PlantFoliage::meshes의 색인이다.
    uint32 leafMesh = 0;
    // 부품의 슬롯마다 PlantExportDraft::slots의 색인이다.
    Array<uint32> slots;
};

struct PlantExportAttachment {
    uint32 part = 0;
    // 나무의 공간이다.
    Transform transform;
    // 정적 메시면 None이다.
    uint32 bone = PlantExportBone::None;
};

// 축은 +Z다.
struct PlantExportCapsule {
    // 본의 공간이다. 정적 메시면 나무의 공간이다.
    Vec3 center;
    Quat rotation;
    float radius = 0.0f;
    float length = 0.0f;
    // 정적 메시면 None이다.
    uint32 bone = PlantExportBone::None;
};

struct PlantExportDraft {
    static constexpr usize MaxVertices = 20000000;
    static constexpr usize MaxAttachments = 65535;
    static constexpr usize MaxSlots = 65535;
    // 물리 에셋의 한도다.
    static constexpr usize MaxBodies = 4096;
    // 배율이 이보다 크지 않은 잎은 뺀다.
    static constexpr float MinLeafScale = 1.0e-4f;

    explicit PlantExportDraft(Allocator& allocator) noexcept
        : mesh(allocator), bones(allocator), slots(allocator), parts(allocator),
          attachments(allocator), capsules(allocator) {
    }

    // 줄기다. 잎을 펼쳤으면 잎도 든다. 다각형 묶음의 이름은 슬롯의 이름이다.
    MeshSource mesh;
    // 정적 메시면 비었다.
    Array<PlantExportBone> bones;
    // 줄기의 것이 먼저다.
    Array<PlantExportSlot> slots;
    Array<PlantExportPart> parts;
    Array<PlantExportAttachment> attachments;
    // 같은 본의 캡슐들은 이어져 있지 않을 수 있다.
    Array<PlantExportCapsule> capsules;
    // 캡슐이 있는 본의 수다. 정적 메시면 0이다.
    usize bodyCount = 0;
};

} // namespace rocks::plant
