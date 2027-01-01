#pragma once

#include "MaterialCookLog.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <MaterialCompiler/MaterialFunctionParameterOverride.h>
#include <MaterialCompiler/MaterialIrParameterOrigin.h>
#include <MaterialCompiler/MaterialStaticParameterValue.h>
#include <MaterialCook/MaterialCookSources.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <MaterialSchema/MaterialParameterReference.h>
#include <MaterialSchema/ParameterKey.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/AssetId.h>

// 쿠킹 파라미터 테이블이다(Docs/Design/MaterialSystem 12.8절 MS3d3 7단계·리뷰 반영 — UE cached
// expression data의 파라미터 목록). 번역 값의 출처마다 소유 그래프의 같은 parameterId 파라미터
// 노드를 모두 값 hook으로 읽어 대조하고(다르면 충돌 — 기본값은 semantic hash 밖이라 적중이면 번역의
// 충돌 진단이 돌지 않는다), custom primitive data 파라미터를 그래프에서 훑어 넣는다. 문서마다
// 파라미터 노드를 한 번만 훑어 parameterId 순 목록으로 두고 출처마다 이진 탐색한다. 항목은 늘
// CompareParameterKeys 순이다(키 순 삽입).
namespace rocks::detail {

// 테이블 입력이다(모두 빌린다).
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

    // 출처 하나의 파라미터를 더한다(같은 키면 값이 같아야 한다 — 이름이 대소문자만 다르면 byte
    // 순으로 작은 이름). 충돌이면 true다(소유 에셋·parameterId·이름을 영어 Log Error로 남긴다).
    // 오류: 소유 그래프가 없거나 그 parameterId 노드가 없음 InvalidArgument, 파라미터 노드
    // 속성·hook 읽기 실패·커브가 atlas에 없음 InvalidArgument(원인 Log Error), 할당 실패.
    Result<bool> AddOrigin(const ParameterTableInputs& inputs,
                           const material::IrParameterOrigin& origin) noexcept;

    // 루트·모은 그래프의 custom primitive data 파라미터를 더한다(IR 파라미터를 만들지 않으므로 —
    // UE GatherDefaultCustomPrimitiveDataParametersFromMaterials가 머티리얼에서 찾는다). 충돌이면
    // true다. 오류: AddOrigin과 같은 읽기 실패, 할당 실패.
    Result<bool> AddPrimitiveData(const ParameterTableInputs& inputs) noexcept;

    // statics에서 루트·모은 그래프의 static 파라미터 노드(StaticSwitch → Bool, StaticComponentMask
    // → ComponentMask) 기본값과 다른 값만 남긴다(12.9절 MS6b 3항 — 그 parameterId 노드가 없거나
    // 모든 노드 기본값과 같으면 뺀다, 순서는 그대로). 모은 함수 인스턴스 override 테이블에
    // (parameterId, 종류)가 있으면 늘 남긴다(MS6c 7항). 오류: AddOrigin과 같은 읽기 실패, 할당
    // 실패.
    Result<void>
    KeepChangedStatics(const ParameterTableInputs& inputs,
                       Array<material::MaterialStaticParameterValue>& statics) noexcept;

    // 만들어진 파라미터(IrParameterOrigin::generated — 지형 14.6.2절)와 이름이 같은 그래프
    // 파라미터가 있는가다(대소문자를 구분하지 않는다). 있으면 이름마다 영어 Log Error를 남긴다.
    // 키가 서로 달라 이름으로 찾는 쪽이 어느 것인지 알 수 없으므로 쿠킹하지 않는다. 출처를 모두
    // 더한 뒤 부른다.
    bool HasReservedName(const ParameterTableInputs& inputs) const noexcept;

    // 출처의 테이블 번호다(없으면 NoMaterialReference — 키 사본 없이 이진 탐색, 할당하지 않는다).
    uint32 IndexOf(const ParameterTableInputs& inputs,
                   const material::IrParameterOrigin& origin) const noexcept;

    // index번째 항목의 기본 텍스처·SVT AssetId다(그 두 형이 아니면 null).
    Guid DefaultTexture(uint32 index) const noexcept;

    // index번째 항목이 글꼴 파라미터인가다(MaterialParameterInfo::isFont).
    bool IsFont(uint32 index) const noexcept;

    usize Size() const noexcept {
        return entries_.Size();
    }

    // 테이블을 out으로 옮긴다(out을 비우고 채운다 — 이름은 names에 intern,
    // HasReferenceValue인 파라미터의 기본 에셋은 textureIndex(type, asset)가 그 종류의 주인 번호
    // 공간 번호로 바꾼다 — 없으면 NoMaterialReference를 돌려주는 함수, null 기본값은
    // NoMaterialReference 그대로). 오류: 기본 에셋을 찾지 못함 InvalidArgument, intern 실패, 할당
    // 실패.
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
        // 글꼴 파라미터인가다. type은 Texture이고 texture는 고른 페이지다(6.15절 5항).
        bool isFont = false;
        AssetId defaultOwner;
    };

    // 문서 하나에서 읽은 파라미터 노드 하나다(기본값은 ResolveParameterDefaults를 거친 값).
    struct NodeValue {
        explicit NodeValue(Allocator& allocator) noexcept : name(allocator) {
        }

        NodeValue(NodeValue&&) noexcept = default;
        NodeValue& operator=(NodeValue&&) noexcept = default;
        NodeValue(const NodeValue&) = delete;
        NodeValue& operator=(const NodeValue&) = delete;

        Guid parameterId;
        String name;
        material::MaterialParameterType type = material::MaterialParameterType::Scalar;
        int32 primitiveDataIndex = material::NoPrimitiveDataIndex;
        double defaults[material::MaterialParameterComponents] = {0.0, 0.0, 0.0, 0.0};
        // 에셋 기본값이다(Font면 글꼴이고 fontPage가 그 페이지 번호다).
        Guid texture;
        int32 fontPage = 0;
        // 커브 atlas 행 기본값을 정하지 못했다(커브가 atlas에 없음 — 테이블에 합칠 때 실패한다,
        // 연결 안 된 노드는 번역도 보지 않으므로 훑기에서는 실패하지 않는다).
        bool curveMissing = false;
        Guid node;
        Guid curve;
        Guid atlas;
    };

    // 문서 하나를 훑은 결과다(nodes는 parameterId 순).
    struct DocumentScan {
        explicit DocumentScan(Allocator& allocator) noexcept : nodes(allocator) {
        }

        DocumentScan(DocumentScan&&) noexcept = default;
        DocumentScan& operator=(DocumentScan&&) noexcept = default;
        DocumentScan(const DocumentScan&) = delete;
        DocumentScan& operator=(const DocumentScan&) = delete;

        const nodegraph::GraphDocument* document = nullptr;
        Array<NodeValue> nodes;
    };

    // 키 부품의 삽입 위치(같거나 큰 첫 항목 번호)다.
    usize LowerBound(AssetId owner, Guid parameterId, material::ParameterScopeKind kind, Guid layer,
                     Span<const Guid> callPath) const noexcept;

    // document를 훑은 결과다(처음이면 훑어 둔다). owner는 Log용 소유 에셋이다.
    Result<const DocumentScan*> Scan(const ParameterTableInputs& inputs,
                                     const nodegraph::GraphDocument& document,
                                     AssetId owner) noexcept;

    // node를 키 부품의 항목으로 더하거나 같은 키 항목과 대조한다(다르면 충돌 true와 Log Error).
    // functionOverride가 있으면 node 기본값 대신 그 값(텍스처는 대상)이다(12.9절 MS6c 3항).
    // defaultOwner는 그 값을 정한 에셋이다(MaterialParameterInfo::defaultOwner).
    Result<bool>
    Merge(const ParameterTableInputs& inputs, const NodeValue& node, AssetId owner,
          AssetId defaultOwner, material::ParameterScopeKind kind, Guid layer,
          Span<const Guid> callPath,
          const material::MaterialFunctionParameterOverride* functionOverride) noexcept;

    Allocator* allocator_;
    Array<Entry> entries_;
    Array<DocumentScan> scans_;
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
        info.isFont = entry.isFont;
        info.primitiveDataIndex = entry.primitiveDataIndex;
        info.defaultOwner = entry.defaultOwner;
        for (usize index = 0; index < material::MaterialParameterComponents; ++index) {
            info.defaults[index] = entry.defaults[index];
        }

        if (material::HasReferenceValue(entry.type) && !(entry.texture == Guid{})) {
            info.texture = textureIndex(entry.type, entry.texture);
            if (info.texture == material::NoMaterialReference) {
                Log::Error(LogMaterialCook,
                           "The default asset {Texture} of parameter {Name} is not in the "
                           "material's reference table of its kind",
                           entry.texture, entry.name.View());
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
