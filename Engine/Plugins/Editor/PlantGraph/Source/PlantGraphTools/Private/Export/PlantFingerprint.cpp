// 내보낼 내용의 지문이다(Docs/Design/Foliage 19.5절). 값을 하나씩 넣어 구조체의 빈 자리가 들지 않게
// 한다.
#include "../Graph/PlantHashPart.h"

#include <Base/InitializerList.h>
#include <PlantGraphTools/Export/PlantFingerprint.h>

namespace rocks::plant {

namespace {

// 같은 내용을 다르게 쓰게 내보내기를 고치면 올린다.
constexpr uint32 PlantExportRevision = 1;

class DraftHasher {
public:
    void Add(uint32 value) noexcept {
        AddRaw(value);
    }

    void Add(uint64 value) noexcept {
        AddRaw(value);
    }

    void Add(float value) noexcept {
        AddRaw(value);
    }

    void Add(double value) noexcept {
        AddRaw(value);
    }

    void Add(const Vec3& value) noexcept {
        Add(value.x);
        Add(value.y);
        Add(value.z);
    }

    void Add(const Quat& value) noexcept {
        Add(value.x);
        Add(value.y);
        Add(value.z);
        Add(value.w);
    }

    void Add(const Transform& value) noexcept {
        for (const double part :
             {value.rotation.x, value.rotation.y, value.rotation.z, value.rotation.w,
              value.translation.x, value.translation.y, value.translation.z, value.scale.x,
              value.scale.y, value.scale.z}) {
            Add(part);
        }
    }

    void Add(StringView text) noexcept {
        HashPlantPart(hasher_, Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()),
                                                 text.ByteCount()));
    }

    void Add(const AssetId& asset) noexcept {
        Add(asset.value.high);
        Add(asset.value.low);
    }

    // T는 빈 자리가 없다.
    template <class T>
    void AddAll(Span<const T> values) noexcept {
        HashPlantPart(hasher_, Span<const uint8>(reinterpret_cast<const uint8*>(values.Data()),
                                                 values.Size() * sizeof(T)));
    }

    void AddCapsules(const PlantExportDraft& draft) noexcept {
        Add(static_cast<uint64>(draft.capsules.Size()));
        for (const PlantExportCapsule& capsule : draft.capsules) {
            Add(capsule.center);
            Add(capsule.rotation);
            Add(capsule.radius);
            Add(capsule.length);
            Add(capsule.bone);
        }

        // 몸은 본의 이름으로 적는다.
        AddBoneNames(draft);
    }

    void AddBoneNames(const PlantExportDraft& draft) noexcept {
        Add(static_cast<uint64>(draft.bones.Size()));
        for (const PlantExportBone& bone : draft.bones) {
            Add(bone.name.View());
        }
    }

    void AddMesh(const MeshSource& mesh) noexcept {
        AddAll(mesh.Positions());
        AddAll(mesh.TriangleCorners());
        AddAll(mesh.PolygonGroups());
        for (uint32 attribute = 0; attribute < mesh.AttributeCount(); ++attribute) {
            AddAttribute(mesh, attribute);
        }
    }

    ContentHash Finish() noexcept {
        return hasher_.Finish();
    }

private:
    template <class T>
    void AddRaw(const T& value) noexcept {
        hasher_.Update(Span<const uint8>(reinterpret_cast<const uint8*>(&value), sizeof(T)));
    }

    void AddAttribute(const MeshSource& mesh, uint32 attribute) noexcept {
        const MeshAttributeInfo info = mesh.AttributeInfo(attribute);
        Add(info.name);
        Add(static_cast<uint32>(info.type));
        Add(static_cast<uint32>(info.channels));
        for (uint32 channel = 0; channel < info.channels; ++channel) {
            switch (info.type) {
            case MeshValueType::Name:
                for (uint32 index = 0; index < mesh.Count(info.element); ++index) {
                    Add(mesh.NameValue(attribute, channel, index));
                }

                break;
            case MeshValueType::BoneInfluences:
                for (uint32 index = 0; index < mesh.Count(info.element); ++index) {
                    AddAll(mesh.Influences(attribute, index));
                }

                break;
            default:
                AddAll(mesh.FloatValues(attribute, channel));
                break;
            }
        }
    }

    ContentHasher hasher_;
};

} // namespace

ContentHash FingerprintPlantExport(const PlantExportSettings& settings,
                                   const PlantExportDraft& draft,
                                   Span<const AssetId> leafMeshes) noexcept {
    DraftHasher hasher;
    hasher.Add(PlantExportRevision);
    hasher.Add(static_cast<uint32>(settings.meshType));
    hasher.Add(static_cast<uint32>(settings.shapePreservation));
    hasher.AddMesh(draft.mesh);
    hasher.AddCapsules(draft);
    for (const PlantExportBone& bone : draft.bones) {
        hasher.Add(bone.parent);
        hasher.Add(bone.pose);
    }

    hasher.Add(static_cast<uint64>(draft.slots.Size()));
    for (const PlantExportSlot& slot : draft.slots) {
        hasher.Add(slot.name.View());
        hasher.Add(slot.material.asset);
        hasher.Add(slot.material.objectPath.View());
    }

    hasher.Add(static_cast<uint64>(draft.parts.Size()));
    for (const PlantExportPart& part : draft.parts) {
        hasher.Add(leafMeshes[part.leafMesh]);
        hasher.AddAll(part.slots.View());
    }

    hasher.Add(static_cast<uint64>(draft.attachments.Size()));
    for (const PlantExportAttachment& attachment : draft.attachments) {
        hasher.Add(attachment.part);
        hasher.Add(attachment.transform);
        hasher.Add(attachment.bone);
    }

    return hasher.Finish();
}

ContentHash FingerprintPlantCapsules(const PlantExportDraft& draft) noexcept {
    if (draft.capsules.IsEmpty()) {
        return {};
    }

    DraftHasher hasher;
    hasher.AddCapsules(draft);
    return hasher.Finish();
}

} // namespace rocks::plant
