#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>

namespace rocks {

// 컬렉션의 값을 다시 읽어야 하는 까닭이다.
enum class ParameterCollectionChangeKind : uint8 {
    // 값을 쓸 수 있게 됐다. 이름은 전부다.
    Ready,
    // Set이나 ResetValues로 값이 바뀌었다. 이름은 Get의 결과가 달라진 것이다.
    Values,
    // 에디터에서 다시 저장한 에셋으로 바꿨다. 이름은 전부다. 없어진 이름이 있을 수 있으므로 Ready
    // 때처럼 처음부터 읽는다.
    Reloaded,
    // 에셋을 읽지 못했다. 이름은 없다.
    Failed
};

// 파라미터 컬렉션의 World 값이 바뀌었다는 알림이다(Docs/Design/MaterialSystem 9.8절 — UE
// UMaterialParameterCollectionInstance의 OnScalarParameterUpdated·OnVectorParameterUpdated).
struct ParameterCollectionChange {
    AssetId collection;
    ParameterCollectionChangeKind kind = ParameterCollectionChangeKind::Values;
    // 종류마다의 이름이다(겹치지 않는다). 알림 함수 안에서만 유효하다.
    Span<const Name> scalars;
    Span<const Name> vectors;
};

using ParameterCollectionObserver = Delegate<void(const ParameterCollectionChange&)>;

// ParameterCollectionSubsystem::AddObserver가 돌려준 등록이다. 기본값은 등록이 없는 것이다.
struct ParameterCollectionObserverHandle {
    AssetId collection;
    DelegateHandle observer;
};

} // namespace rocks
