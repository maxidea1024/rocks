#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialStandIn.h"
#include "MaterialTemporaryAsset.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AppliedAssetReader.h>
#include <MaterialSchema/MaterialTraitEnums.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;
class MaterialCookCatalog;
struct MaterialCookGatherContext;
struct MaterialFunctionChain;

} // namespace rocks

namespace rocks::editor {

// 함수 인스턴스를 머티리얼 인스턴스처럼 읽게 하는 임시 객체들이다(Docs/Design/MaterialEditor 15.7절
// MED120). 셋이 사슬을 이룬다: 사슬 끝 함수를 보이는 머티리얼, 부모 함수 인스턴스들을 합친
// 인스턴스(부모가 함수면 없다), 편집하는 인스턴스의 값만 가진 인스턴스. 그래서 줄·진단·미리보기는
// 머티리얼 인스턴스의 코드를 그대로 쓰고, 덮은 값과 물려받은 값도 가려진다. 모두 메모리에만 있다.
//
// 임시 머티리얼은 함수와 같은 AssetId를 갖는다. 함수에 바로 든 파라미터의 키가 그 id를 갖게 되어,
// 줄의 키를 그대로 함수 인스턴스에 쓸 수 있다.
//
// 사용 예(인스턴스 창의 줄):
//   if (auto shown = standIn.Refresh()) {
//       (void)ListMaterialInstanceRows(packages, catalog, shown.Value(), rows, standIn.Reader());
//   }
//   ... 값만 바꾼 뒤 ...
//   if (standIn.RefreshValues()) { (void)ReadMaterialInstanceRowValues(...); }
//
// 수명: Sources가 가리키는 것은 이 객체보다 오래 산다. 준 객체는 다음 Refresh까지다. 소유 스레드
// 전용이다.
class MaterialFunctionInstanceStandIn final : public MaterialStandIn {
public:
    struct Sources {
        EditorPackageSet& packages;
        const MaterialCookCatalog& catalog;
        // MaterialFunctionInstance 객체와 그 에셋이다.
        ObjectHandle instance{};
        AssetId asset{};
        // 다른 창이 적용하지 않은 에셋을 적용한 판으로 읽는다(없으면 열린 판).
        AppliedAssetReader* applied = nullptr;
    };

    MaterialFunctionInstanceStandIn(Allocator& allocator, const Sources& sources) noexcept;
    ~MaterialFunctionInstanceStandIn() noexcept;

    MaterialFunctionInstanceStandIn(const MaterialFunctionInstanceStandIn&) = delete;
    MaterialFunctionInstanceStandIn& operator=(const MaterialFunctionInstanceStandIn&) = delete;

    // 사슬을 다시 읽고 모두 다시 채워, 편집하는 인스턴스의 자리를 준다. 부모가 없으면 부모가 없는
    // 인스턴스다. 오류: MaterialStandIn::Refresh의 오류, 사슬이 돌거나 너무 길면 CorruptData, 사슬
    // 끝이 MaterialFunction이 아니면 TypeMismatch. 실패해도 Assets는 그때까지 읽은 것이다.
    Result<ObjectHandle> Refresh() noexcept override;

    // 편집하는 인스턴스의 값만 다시 옮긴다. 부모나 함수가 바뀌었으면 Refresh를 부른다. 오류는
    // Refresh와 같다.
    Result<ObjectHandle> RefreshValues() noexcept;

    ObjectHandle Function() const noexcept override {
        return function_;
    }

    AssetId FunctionAsset() const noexcept override {
        return function_.IsNull() ? AssetId{} : functionAsset_;
    }

    // 편집하는 인스턴스의 자리다(Refresh 전이면 null).
    ObjectHandle Instance() const noexcept {
        return own_.Object();
    }

    // 사슬 끝 함수의 쓰임이다(함수를 읽지 못했으면 비었다).
    const Optional<material::MaterialFunctionUsage>& Usage() const noexcept {
        return usage_;
    }

    // 마지막 Refresh가 읽은 함수의 출력 노드다(ListMaterialFunctionOutputs의 순서). 함수가 그 뒤에
    // 바뀌었어도 임시 머티리얼의 그래프와 맞는다. 함수를 읽지 못했으면 비었다.
    const Array<Guid>& Outputs() const noexcept {
        return outputs_;
    }

    // 마지막 Refresh가 읽은 사슬의 에셋이다. 가까운 부모가 먼저고 함수가 끝이다. 편집하는
    // 인스턴스는 없다. 하나라도 바뀌면 Refresh를 다시 부른다.
    Span<const AssetId> Assets() const noexcept {
        return assets_.View();
    }

    // Instance의 사슬을 적용한 판으로 읽는 길이다. 임시 머티리얼은 함수와 id가 같으므로, 그것을
    // 함수의 적용한 판으로 바꾸지 않게 한다. Sources::applied가 없으면 null이다.
    AppliedAssetReader* Reader() noexcept {
        return sources_.applied != nullptr ? &reader_ : nullptr;
    }

private:
    class ChainReader final : public AppliedAssetReader {
    public:
        explicit ChainReader(const MaterialFunctionInstanceStandIn& owner) noexcept
            : owner_(owner) {
        }

        Result<ObjectHandle> OpenApplied(AssetId asset) noexcept override;
        EditorPackageStamp StampApplied(AssetId asset) const noexcept override;

    private:
        const MaterialFunctionInstanceStandIn& owner_;
    };

    // 읽은 사슬의 에셋과 미리보기 메시와 쓰임을 기억한다.
    Result<void> NoteChain(const MaterialFunctionChain& chain) noexcept;
    // 함수의 임시 머티리얼을 채운다. 다른 함수가 되었으면 임시 객체를 새로 만든다.
    Result<void> FillFunction(const MaterialCookGatherContext& gather) noexcept;
    // 부모 함수 인스턴스들을 합친 자리를 채운다.
    Result<void> FillParents(const MaterialCookGatherContext& gather,
                             Span<const ObjectHandle> parents) noexcept;
    Result<void> FillOwn(const MaterialCookGatherContext& gather) noexcept;
    // target을 instances를 합친 값과 parent로 채운다. parent가 null이면 비운다.
    Result<void> Fill(const MaterialCookGatherContext& gather, ObjectHandle target,
                      Span<const ObjectHandle> instances, ObjectHandle parent) noexcept;
    Result<void> DiscardAll() noexcept;

    Sources sources_;
    ChainReader reader_;
    // 부순 순서는 거꾸로다: 가리키는 것이 먼저다.
    MaterialTemporaryAsset material_;
    MaterialTemporaryAsset parents_;
    MaterialTemporaryAsset own_;
    // own_의 부모다(없으면 null).
    ObjectHandle ownParent_{};
    ObjectHandle function_{};
    // 임시 머티리얼을 만든 함수의 에셋이다. 함수를 읽지 못해도 DiscardAll까지 남는다.
    AssetId functionAsset_{};
    Optional<material::MaterialFunctionUsage> usage_;
    // 부모 사슬에서 처음 만난 미리보기 메시다.
    AssetId inheritedMesh_{};
    Array<Guid> outputs_;
    Array<AssetId> assets_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
