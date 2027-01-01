#include <Renderer/RenderScene.h>

#include <Core/Move.h>

// 장면 행의 custom primitive data다(Docs/Design/Renderer 58.2·58.4·58.6절).
namespace rocks::render {

Result<void> RenderScene::ReserveCustomPrimitiveData(const SceneChangeList& changes) noexcept {
    const auto make = [this](RenderInstanceId id,
                             Span<const float> values) noexcept -> Result<void> {
        if (values.IsEmpty() || id.IsNull() || id.slot.index >= customPrimitiveData_.Size() ||
            customPrimitiveData_[id.slot.index]) {
            return Result<void>::Success();
        }

        auto created = UniquePtr<RowCustomPrimitiveData>::TryMake(*allocator_);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        customPrimitiveData_[id.slot.index] = Move(created.Value());
        return Result<void>::Success();
    };
    for (const RenderInstanceAdd& add : changes.adds) {
        if (auto made = make(add.id, add.desc.customPrimitiveData); !made) {
            return made;
        }
    }

    for (const RenderCustomPrimitiveDataUpdate& update : changes.customPrimitiveDataUpdates) {
        if (auto made = make(update.id, update.values); !made) {
            return made;
        }
    }

    return Result<void>::Success();
}

bool RenderScene::HasDisplacedMaterial(uint32 row,
                                       const RenderMaterialTable& materials) const noexcept {
    const auto displaces = [&materials](Span<const RenderMaterialId> sections) noexcept {
        for (const RenderMaterialId id : sections) {
            const RenderMaterial* const material = materials.Find(id);
            if (material != nullptr && material->traits.usesDisplacement) {
                return true;
            }
        }

        return false;
    };
    return displaces(SectionMaterials(row)) || displaces(PolyteSectionMaterials(row));
}

void RenderScene::ApplyCustomPrimitiveDataUpdates(const SceneChangeList& changes,
                                                  const RenderMaterialTable& materials,
                                                  uint64 frame) noexcept {
    for (const RenderCustomPrimitiveDataUpdate& update : changes.customPrimitiveDataUpdates) {
        if (!CheckLive(update.id, "custom primitive data update")) {
            continue;
        }

        const uint32 row = update.id.slot.index;
        // 자료가 없으면 받은 적이 없고 이번 값도 비었다(Reserve가 나머지를 만들었다).
        RowCustomPrimitiveData* const data = customPrimitiveData_[row].Get();
        if (data == nullptr) {
            continue;
        }

        const bool isFirstChange = data->ChangeFrame() != frame;
        if (!data->Update(update.values, frame)) {
            continue;
        }

        if (isFirstChange) {
            // 자리는 Reserve가 확보했고 행은 프레임마다 한 번만 들어간다.
            (void)customDataChangedThis_.TryPushBack(row);
        }

        // 행의 값만 바뀌었으므로 묶음의 자리를 다시 올리지 않는다. 모양은 깊이가 머티리얼을 읽을
        // 때만 바뀐다.
        ListDirty(row, frame);
        virtualTextureRows_.Touch(row);
        if (DepthUsesMaterial(row) || HasDisplacedMaterial(row, materials)) {
            MarkRowShape(row, frame, ShapeCause::Vertices);
        }
    }
}

void RenderScene::SettleCustomPrimitiveData(uint64 frame) noexcept {
    for (const uint32 row : customDataChangedLast_) {
        if (alive_[row] && customPrimitiveData_[row]->Settle(frame)) {
            ListDirty(row, frame);
        }
    }

    customDataChangedLast_.Clear();
    (void)customDataChangedLast_.TryAppend(customDataChangedThis_.View());
    customDataChangedThis_.Clear();
}

} // namespace rocks::render
