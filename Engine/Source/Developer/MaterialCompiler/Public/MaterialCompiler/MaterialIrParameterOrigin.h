#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <MaterialCompiler/MaterialIrType.h>
#include <MaterialSchema/MaterialParameterType.h>
#include <MaterialSchema/ParameterKey.h>

// 번역의 파라미터 출처 하나다(Docs/Design/MaterialSystem 12.8절 MS3d1, 9.2절 ParameterKey). 수
// 파라미터와 파라미터 텍스처의 IR 정체 Guid(함수 안이면 호출 경로를 섞은 hash)마다 하나이고, 쿠킹
// 처리기가 ParameterKey·이름·기본값(노드 hook)을 다시 찾는 데 쓴다.
//
// 사용 예:
//   if (const IrParameterOrigin* origin = module.FindParameterOrigin(parameter.id)) {
//       key.parameterId = origin->parameterId;
//   }
namespace rocks::material {

struct IrParameterOrigin {
    explicit IrParameterOrigin(Allocator& allocator) noexcept
        : callPath(allocator), name(allocator) {
    }

    IrParameterOrigin(IrParameterOrigin&&) noexcept = default;
    IrParameterOrigin& operator=(IrParameterOrigin&&) noexcept = default;
    IrParameterOrigin(const IrParameterOrigin&) = delete;
    IrParameterOrigin& operator=(const IrParameterOrigin&) = delete;

    // IR 정체(IrParameter::id·파라미터 IrTexture::id)다.
    Guid identity;
    // 파라미터 노드를 담은 그래프의 에셋이다(함수 인스턴스로 부른 함수면 인스턴스, MaterialSample로
    // 펼친 머티리얼이면 그 머티리얼, 루트 그래프는 null — 처리기가 루트 Material id로 채운다).
    Guid owner;
    // 파라미터 노드의 ParameterId(정체 hash 전 원래 값)다.
    Guid parameterId;
    ParameterScopeKind scope = ParameterScopeKind::Global;
    // Layer·LayerBlend의 레이어 Guid다(그 밖은 null).
    Guid layer;
    // 루트부터의 원본 호출 노드 id(FunctionCall·MaterialSample·레이어 노드 — 바깥 → 안)다. 공유
    // 파라미터는 빈다.
    Array<Guid> callPath;
    // 파라미터 이름(노드 parameterName)이다.
    String name;
    // 기본값을 덮은 함수 인스턴스 AssetId 값이다(12.9절 MS6c 3항 — 없으면 null). 값은 담지 않는다:
    // 쿠킹이 그 snapshot override 테이블에서 (parameterId, callPath 끝 overrideCalls개, 종류)로
    // 다시 읽는다(값 너겟은 기본값을 담지 않는다).
    Guid overrideFunction;
    // 그 함수 인스턴스 호출부터 노드까지의 호출 수다(callPath 끝 몇 개가 상대 callPath인가 — 공유
    // 파라미터는 0).
    uint32 overrideCalls = 0;

    // 그래프에 노드가 없이 번역이 만든 파라미터인가다(Docs/Design/Terrain 14.6.2절 — 칠 layer
    // weight). 참이면 owner는 GeneratedMaterialParameterOwner, scope는 Global이고, 노드에서 읽을
    // 값이 없으므로 아래 칸이 종류와 기본값을 준다. 거짓이면 아래 칸은 쓰지 않는다.
    bool generated = false;
    MaterialParameterType type = MaterialParameterType::Scalar;
    double defaults[MaxIrComponents] = {0.0, 0.0, 0.0, 0.0};
    // Texture 종류의 기본 텍스처 에셋이다(그 밖은 null).
    Guid texture;
};

// source를 out에 복사한다. 오류: 할당 실패.
inline Result<void> CopyIrParameterOrigin(const IrParameterOrigin& source,
                                          IrParameterOrigin& out) noexcept {
    out.identity = source.identity;
    out.owner = source.owner;
    out.parameterId = source.parameterId;
    out.scope = source.scope;
    out.layer = source.layer;
    out.callPath.Clear();
    if (auto copied = out.callPath.TryAppend(source.callPath.View()); !copied) {
        return copied;
    }

    out.overrideFunction = source.overrideFunction;
    out.overrideCalls = source.overrideCalls;
    out.generated = source.generated;
    out.type = source.type;
    for (usize index = 0; index < MaxIrComponents; ++index) {
        out.defaults[index] = source.defaults[index];
    }

    out.texture = source.texture;
    return out.name.TryAssign(source.name.View());
}

} // namespace rocks::material
