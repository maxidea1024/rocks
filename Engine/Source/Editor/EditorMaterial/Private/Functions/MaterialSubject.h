#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class Material;
class MaterialFunction;
class NamePool;
struct ObjectAccessContext;
class ObjectRegistry;

} // namespace rocks

namespace rocks::editor {

// 머티리얼 창이 고치는 에셋의 종류다.
enum class MaterialSubjectKind : uint8 {
    Material,
    Function,
    Layer,
    LayerBlend
};

inline bool IsFunctionSubject(MaterialSubjectKind kind) noexcept {
    return kind != MaterialSubjectKind::Material;
}

// material이 정적 메시용 셰이더를 만든다고 선언했는가다. 아니면 미리보기가 메시의 입력을 더한다.
bool DeclaresStaticMeshInput(const Material& material, const NamePool& names) noexcept;

// 머티리얼 창이 고치는 에셋을 읽은 것이다(Docs/Design/MaterialEditor 15.6절 "창" 1항). 머티리얼과
// 함수는 그래프와 배치가 같은 모양이므로, 창의 부품은 어느 것인지 가리지 않고 이것으로 읽는다.
//
// 사용 예:
//   auto subject = MaterialSubject::Read(registry, access, object);
//   if (subject) { Show(subject.Value().Graph(), subject.Value().Layout()); }
//
// 수명: 객체를 빌려 쥐므로 읽은 함수 안에서 끝낸다. 스레드: Registry의 소유 스레드 전용이다.
class MaterialSubject final {
public:
    // 오류: 둘 다 아니면 TypeMismatch, 객체 조회 오류.
    static Result<MaterialSubject> Read(ObjectRegistry& registry, const ObjectAccessContext& access,
                                        ObjectHandle object) noexcept;

    MaterialSubjectKind Kind() const noexcept {
        return kind_;
    }

    const nodegraph::GraphDocument& Graph() const noexcept {
        return *graph_;
    }

    const nodegraph::GraphDocumentLayout& Layout() const noexcept {
        return *layout_;
    }

    // 머티리얼의 기본 속성이다. 함수면 그것을 보이는 임시 머티리얼의 것이다.
    const material::MaterialTraitsDesc& Traits() const noexcept {
        return traits_;
    }

    // 미리보는 사본이 정적 메시용 셰이더를 만드는가다(DeclaresStaticMeshInput). 함수의 임시
    // 머티리얼은 늘 만든다. names는 에셋 Registry의 것이다.
    bool HasStaticMeshInput(const NamePool& names) const noexcept;

    // 에셋이 기억하는 미리보기 메시다(함수에는 없다).
    AssetId PreviewMesh() const noexcept {
        return previewMesh_;
    }

private:
    MaterialSubject() noexcept = default;

    Borrow<Material> material_;
    Borrow<MaterialFunction> function_;
    MaterialSubjectKind kind_ = MaterialSubjectKind::Material;
    const nodegraph::GraphDocument* graph_ = nullptr;
    const nodegraph::GraphDocumentLayout* layout_ = nullptr;
    material::MaterialTraitsDesc traits_{};
    AssetId previewMesh_{};
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
