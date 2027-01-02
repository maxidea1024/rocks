#pragma once

// 지형 렌더 송신 시험의 가짜 머티리얼 접점과 파생 에셋 창구다(Docs/Design/Terrain 14.7.2절):
// 런타임 머티리얼마다 부모, 사용자 수, 넣은 값을 기억한다. 실제 접점처럼 이름의 종류가 맞지 않는
// 값은 넣지 않고 성공한다. 이름의 종류는 그 머티리얼에 처음 넣은 값의 종류다.
#include <AssetRuntime/DerivedAsset.h>
#include <AssetRuntime/DerivedAssetRecipes.h>
#include <Core/Math/Color.h>
#include <Core/Text/Name.h>
#include <TestSupport/Test.h>
#include <World/Materials/RenderMaterialScene.h>

#include "TerrainRenderSendScene.h"

namespace rocks::test::terrain_render_send {

// 런타임 머티리얼을 배열에 적는 접점이다. 만들기와 놓기는 SendFakeScene의 호출 기록에도 남겨 지형
// 렌더 장면 호출과의 순서를 본다. 삽입 텍스처는 그 순간 장면에 있어야 한다.
class SendFakeMaterials final : public RenderMaterialScene {
public:
    static constexpr usize MaxMaterials = 64;
    // Layer Usage 표시 머티리얼이 색 16개를 쓴다.
    static constexpr usize MaxValues = 16;
    static constexpr uint32 StoreNumber = 7;

    struct VectorValue {
        Name parameter;
        LinearColor value;
    };

    struct TextureValue {
        Name parameter;
        SlotHandle texture{};
    };

    struct ScalarValue {
        Name parameter;
        float value = 0.0f;
    };

    // 텍스처 에셋 값이다(지형 proxy의 값 API).
    struct AssetValue {
        Name parameter;
        AssetId texture;
    };

    struct Material {
        RuntimeMaterialId id;
        AssetId parent;
        uint32 users = 0;
        VectorValue vectors[MaxValues];
        usize vectorCount = 0;
        TextureValue textures[MaxValues];
        usize textureCount = 0;
        ScalarValue scalars[MaxValues];
        usize scalarCount = 0;
        AssetValue assets[MaxValues];
        usize assetCount = 0;
    };

    explicit SendFakeMaterials(SendFakeScene& scene) noexcept : scene_(scene) {
    }

    Result<RuntimeMaterialId> CreateRuntimeMaterial(AssetId parent) noexcept override {
        scene_.RecordMaterial(SendCall::CreateMaterial);
        if (parent.IsNull()) {
            return Result<RuntimeMaterialId>::Failure(ErrorCode::InvalidArgument);
        }

        // 자리를 다 쓰면 놓은 자리를 새 세대로 다시 쓴다.
        usize index = createdCount;
        for (usize at = 0; at < MaxMaterials && index == MaxMaterials; ++at) {
            index = materials[at].users == 0 ? at : index;
        }

        if (failCreate || index == MaxMaterials) {
            return Result<RuntimeMaterialId>::Failure(ErrorCode::OutOfMemory);
        }

        const uint32 generation = materials[index].id.slot.generation + 1;
        Material& material = materials[index];
        material = Material{};
        material.id.slot = SlotHandle{static_cast<uint32>(index), generation};
        material.id.store = StoreNumber;
        material.parent = parent;
        material.users = 1;
        createdCount += index == createdCount ? 1 : 0;
        return Result<RuntimeMaterialId>::Success(material.id);
    }

    Result<void> AddRuntimeMaterialUser(RuntimeMaterialId id) noexcept override {
        Material* material = Edit(id);
        if (material == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        ++material->users;
        return Result<void>::Success();
    }

    void ReleaseRuntimeMaterial(RuntimeMaterialId id) noexcept override {
        scene_.RecordMaterial(SendCall::ReleaseMaterial);
        Material* material = Edit(id);
        CHECK(material != nullptr);
        if (material != nullptr) {
            --material->users;
        }
    }

    AssetId RuntimeMaterialParent(RuntimeMaterialId id) const noexcept override {
        const Material* material = Find(id);
        return material != nullptr ? material->parent : AssetId{};
    }

    Result<void> SetVector(RuntimeMaterialId id, Name parameter, const LinearColor& value,
                           RuntimeMaterialMissing missing) noexcept override {
        CHECK(missing == expectedMissing);
        Material* material = Edit(id);
        if (failSetVector) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (material == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (Has(material->scalars, material->scalarCount, parameter) ||
            Has(material->assets, material->assetCount, parameter)) {
            return Result<void>::Success();
        }

        return Put(material->vectors, material->vectorCount, VectorValue{parameter, value});
    }

    Result<void> SetInsertedTexture(RuntimeMaterialId id, Name parameter, SlotHandle texture,
                                    RuntimeMaterialMissing missing) noexcept override {
        CHECK(missing == expectedMissing);
        Material* material = Edit(id);
        if (material == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (!scene_.HasTexture(texture)) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        if (failSetTexture) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return Put(material->textures, material->textureCount, TextureValue{parameter, texture});
    }

    Result<void> SetScalar(RuntimeMaterialId id, Name parameter, float value,
                           RuntimeMaterialMissing missing) noexcept override {
        CHECK(missing == expectedMissing);
        ++scalarCalls;
        Material* material = Edit(id);
        if (scalarCalls == failScalarCall) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (material == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (Has(material->vectors, material->vectorCount, parameter) ||
            Has(material->assets, material->assetCount, parameter)) {
            return Result<void>::Success();
        }

        return Put(material->scalars, material->scalarCount, ScalarValue{parameter, value});
    }

    Result<void> SetTexture(RuntimeMaterialId id, Name parameter, AssetId texture,
                            RuntimeMaterialMissing missing) noexcept override {
        CHECK(missing == expectedMissing);
        Material* material = Edit(id);
        if (material == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (Has(material->scalars, material->scalarCount, parameter) ||
            Has(material->vectors, material->vectorCount, parameter)) {
            return Result<void>::Success();
        }

        return Put(material->assets, material->assetCount, AssetValue{parameter, texture});
    }

    // 지형 송신이 쓰지 않는 함수들이다.
    Result<void> SetDoubleVector(RuntimeMaterialId, Name, const Vec4d&,
                                 RuntimeMaterialMissing) noexcept override {
        return Unused();
    }

    Result<void> SetBool(RuntimeMaterialId, Name, bool, RuntimeMaterialMissing) noexcept override {
        return Unused();
    }

    Result<void> ClearValue(RuntimeMaterialId, Name) noexcept override {
        return Unused();
    }

    Result<void> ClearValues(RuntimeMaterialId) noexcept override {
        return Unused();
    }

    Result<void> CopyValues(RuntimeMaterialId, RuntimeMaterialId) noexcept override {
        return Unused();
    }

    Result<float> GetScalar(RuntimeMaterialId, Name) const noexcept override {
        return Result<float>::Failure(ErrorCode::Unsupported);
    }

    Result<LinearColor> GetVector(RuntimeMaterialId, Name) const noexcept override {
        return Result<LinearColor>::Failure(ErrorCode::Unsupported);
    }

    Result<AssetId> GetTexture(RuntimeMaterialId, Name) const noexcept override {
        return Result<AssetId>::Failure(ErrorCode::Unsupported);
    }

    Result<void> SetRenderTarget(RuntimeMaterialId, Name, RuntimeRenderTargetId,
                                 RuntimeMaterialMissing) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<RuntimeRenderTargetId> GetRenderTarget(RuntimeMaterialId, Name) const noexcept override {
        return Result<RuntimeRenderTargetId>::Failure(ErrorCode::Unsupported);
    }

    Result<void> SetVirtualTexture(RuntimeMaterialId, Name, AssetId,
                                   RuntimeMaterialMissing) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<AssetId> GetVirtualTexture(RuntimeMaterialId, Name) const noexcept override {
        return Result<AssetId>::Failure(ErrorCode::Unsupported);
    }

    RuntimeMaterialParameterState FindParameter(const SceneMaterialRef&, Name,
                                                RuntimeMaterialValueKind) const noexcept override {
        return RuntimeMaterialParameterState::Unknown;
    }

    Result<uint32> FindPrimitiveDataIndex(const SceneMaterialRef&, Name,
                                          RuntimeMaterialValueKind) const noexcept override {
        return Result<uint32>::Failure(ErrorCode::Unsupported);
    }

    // 사용자가 남은 머티리얼이다(모르거나 놓았으면 null).
    const Material* Find(RuntimeMaterialId id) const noexcept {
        for (usize index = 0; index < createdCount; ++index) {
            if (materials[index].id == id && materials[index].users > 0) {
                return &materials[index];
            }
        }

        return nullptr;
    }

    // 사용자가 남은 머티리얼 수다.
    usize LiveCount() const noexcept {
        usize count = 0;
        for (usize index = 0; index < createdCount; ++index) {
            count += materials[index].users > 0 ? 1 : 0;
        }

        return count;
    }

    // 값을 넣는 쪽이 넘겨야 하는 처리다: 지형 송신은 Ignore, 편집 표시는 Report다.
    RuntimeMaterialMissing expectedMissing = RuntimeMaterialMissing::Ignore;
    bool failCreate = false;
    bool failSetVector = false;
    bool failSetTexture = false;
    // 이 번째 SetScalar가 실패한다(0이면 실패하지 않는다).
    usize failScalarCall = 0;
    usize scalarCalls = 0;
    Material materials[MaxMaterials];
    // 만든 누적 수다(MaxMaterials까지 센다).
    usize createdCount = 0;

private:
    Material* Edit(RuntimeMaterialId id) noexcept {
        return const_cast<Material*>(Find(id));
    }

    template <class Value>
    static bool Has(const Value (&values)[MaxValues], usize count, Name parameter) noexcept {
        for (usize index = 0; index < count; ++index) {
            if (values[index].parameter == parameter) {
                return true;
            }
        }

        return false;
    }

    // 같은 이름의 값을 바꾸거나 새로 적는다.
    template <class Value>
    static Result<void> Put(Value (&values)[MaxValues], usize& count, const Value& value) noexcept {
        for (usize index = 0; index < count; ++index) {
            if (values[index].parameter == value.parameter) {
                values[index] = value;
                return Result<void>::Success();
            }
        }

        if (count == MaxValues) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        values[count++] = value;
        return Result<void>::Success();
    }

    static Result<void> Unused() noexcept {
        CHECK(false);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    SendFakeScene& scene_;
};

// 저장하지 않은 조합의 창구다. 쥔 사용 수를 세고, fail이면 생성기가 값을 거부한 것처럼 실패한다.
class SendFakeRecipes final : public DerivedAssetRecipes {
public:
    Result<DerivedAssetUse> Acquire(const DerivedAssetRecipeView& recipe) noexcept override {
        ++acquires;
        if (failure != ErrorCode::None) {
            return Result<DerivedAssetUse>::Failure(failure);
        }

        auto id = DerivedAssetId(recipe);
        if (!id) {
            return Result<DerivedAssetUse>::Failure(id.Error());
        }

        ++held;
        return Result<DerivedAssetUse>::Success(MakeUse(*this, id.Value()));
    }

    ErrorCode failure = ErrorCode::None;
    uint32 acquires = 0;
    uint32 held = 0;

private:
    void Release(AssetId) noexcept override {
        --held;
    }
};

} // namespace rocks::test::terrain_render_send
