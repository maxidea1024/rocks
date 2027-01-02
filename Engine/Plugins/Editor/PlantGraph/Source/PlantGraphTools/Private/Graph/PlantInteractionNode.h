#pragma once

#include <Core/Containers/Array.h>
#include <PlantGraph/Nodes/PlantInteractionSettings.h>
#include <PlantGraphTools/Edits/PlantInteraction.h>
#include <PlantGraphTools/Graph/PlantNodeType.h>

namespace rocks::plant {

// Object Interaction 노드의 계산이다(Docs/Design/Foliage 16.9절).
class PlantInteractionWork final : public PlantNodeWork {
public:
    explicit PlantInteractionWork(Allocator& allocator) noexcept
        : colliders_(allocator), meshes_(allocator) {
    }

    // 오류: 설정을 읽는 오류, 메시를 얻는 오류(source.problem에 까닭을 적는다).
    Result<void> Load(const PlantSettingsSource& source) noexcept;

    Result<PlantValue> Run(PlantNodeCall& call) const noexcept override;

    ContentHash OutsideHash() const noexcept override {
        return outsideHash_;
    }

private:
    // mesh는 계산할 때 연다.
    Array<PlantCollider> colliders_;
    Array<SharedPtr<const PlantSourceMesh>> meshes_;
    ContentHash outsideHash_;
};

} // namespace rocks::plant
