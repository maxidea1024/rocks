#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <MaterialCompiler/MaterialIrParameterOrigin.h>
#include <MaterialCook/MaterialCookSources.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/AssetId.h>

// 쿠킹 파라미터 표다(Docs/Design/MaterialSystem 12.8절 MS3d3 7단계 — UE cached expression data의
// 파라미터 목록). 번역 값의 출처마다 소유 그래프의 같은 parameterId 파라미터 노드를 모두 값
// hook으로 읽어 대조하고(다르면 충돌 — 기본값은 semantic hash 밖이라 적중이면 번역의 충돌 진단이
// 돌지 않는다), custom primitive data 파라미터를 그래프에서 훑어 넣고, ParameterKey 순으로
// 정렬한다.
namespace rocks::detail {

// 표 입력이다(모두 빌린다).
struct ParameterTableInputs {
    const material::MaterialNodeCatalog* catalog = nullptr;
    const nodegraph::GraphDocument* root = nullptr;
    // 루트 그래프 출처(소유 null)의 소유 에셋이다(쿠킹 대상 Material).
    AssetId rootAsset{};
    const MaterialCookSources* sources = nullptr;
};

class ParameterTable {
public:
    explicit ParameterTable(Allocator& allocator) noexcept;

    // 출처 하나의 파라미터를 더한다(같은 키면 값이 같아야 한다). 충돌이면 true다. 오류: 소유
    // 그래프에 그 parameterId 노드가 없거나 hook이 읽지 못함(번역이 이미 읽은 노드라 생기지 않는다)
    // InvalidArgument, 할당 실패.
    Result<bool> AddOrigin(const ParameterTableInputs& inputs,
                           const material::IrParameterOrigin& origin) noexcept;

    // 루트·모은 그래프의 custom primitive data 파라미터를 더한다(IR 파라미터를 만들지 않으므로 —
    // UE GatherDefaultCustomPrimitiveDataParametersFromMaterials가 머티리얼에서 찾는다). 충돌이면
    // true다. 오류: 할당 실패.
    Result<bool> AddPrimitiveData(const ParameterTableInputs& inputs) noexcept;

    // ParameterKey 순으로 정렬한다(AddOrigin·AddPrimitiveData를 다 부른 뒤).
    void Sort() noexcept;

    // 출처의 표 번호다(없으면 NoMaterialReference).
    uint32 IndexOf(const ParameterTableInputs& inputs,
                   const material::IrParameterOrigin& origin) const noexcept;

    // index번째 항목의 기본 텍스처 AssetId다(텍스처 파라미터가 아니면 null).
    Guid DefaultTexture(uint32 index) const noexcept;

    usize Size() const noexcept {
        return entries_.Size();
    }

    // 표를 out으로 옮긴다(out을 비우고 채운다 — 이름은 names에 intern, 기본 텍스처는 textureIndex가
    // Material::referencedTextures 번호로 바꾼다 — 없으면 NoMaterialReference를 돌려주는 함수).
    // 오류: 기본 텍스처를 찾지 못함 InvalidArgument, intern 실패, 할당 실패.
    template <class TextureIndex>
    Result<void> Emit(NamePool& names, TextureIndex&& textureIndex,
                      Array<material::MaterialParameterInfo>& out) const noexcept;

private:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : key(allocator), name(allocator) {
        }

        Entry(Entry&&) noexcept = default;
        Entry& operator=(Entry&&) noexcept = default;
        Entry(const Entry&) = delete;
        Entry& operator=(const Entry&) = delete;

        material::ParameterKey key;
        String name;
        material::MaterialParameterType type = material::MaterialParameterType::Scalar;
        int32 primitiveDataIndex = material::NoPrimitiveDataIndex;
        double defaults[material::MaterialParameterComponents] = {0.0, 0.0, 0.0, 0.0};
        Guid texture;
    };

    // key의 항목 번호다(없으면 Size()).
    usize Find(const material::ParameterKey& key) const noexcept;

    // entry를 더하거나(새 키) 같은 키 항목과 대조한다(다르면 충돌 true).
    Result<bool> Merge(Entry&& entry) noexcept;

    Allocator* allocator_;
    Array<Entry> entries_;
};

template <class TextureIndex>
Result<void> ParameterTable::Emit(NamePool& names, TextureIndex&& textureIndex,
                                  Array<material::MaterialParameterInfo>& out) const noexcept {
    out.Clear();
    for (const Entry& entry : entries_) {
        material::MaterialParameterInfo info(out.GetAllocator());
        info.key.ownerAssetId = entry.key.ownerAssetId;
        info.key.parameterId = entry.key.parameterId;
        info.key.scope.kind = entry.key.scope.kind;
        info.key.scope.layer = entry.key.scope.layer;
        if (auto copied = info.key.scope.callPath.TryAppend(entry.key.scope.callPath.View());
            !copied) {
            return copied;
        }

        auto name = names.TryIntern(entry.name.View());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        info.name = name.Value();
        info.type = entry.type;
        info.primitiveDataIndex = entry.primitiveDataIndex;
        for (usize index = 0; index < material::MaterialParameterComponents; ++index) {
            info.defaults[index] = entry.defaults[index];
        }

        if (entry.type == material::MaterialParameterType::Texture && !(entry.texture == Guid{})) {
            info.texture = textureIndex(entry.texture);
            if (info.texture == material::NoMaterialReference) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        if (auto pushed = out.TryPushBack(Move(info)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::detail
