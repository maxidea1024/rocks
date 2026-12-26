#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialSubject.h"

#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <MaterialCook/MaterialFunctionPreview.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

MaterialSubjectKind KindOf(material::MaterialFunctionUsage usage) noexcept {
    switch (usage) {
    case material::MaterialFunctionUsage::Layer:
        return MaterialSubjectKind::Layer;
    case material::MaterialFunctionUsage::LayerBlend:
        return MaterialSubjectKind::LayerBlend;
    case material::MaterialFunctionUsage::General:
        break;
    }

    return MaterialSubjectKind::Function;
}

} // namespace

bool DeclaresStaticMeshInput(const Material& material, const NamePool& names) noexcept {
    const auto name = names.TryFind(material::StaticMeshVertexInputName);
    return name && material::ContainsVertexInput(material.usage, name.Value());
}

Result<MaterialSubject> MaterialSubject::Read(ObjectRegistry& registry,
                                              const ObjectAccessContext& access,
                                              ObjectHandle object) noexcept {
    using Out = Result<MaterialSubject>;
    MaterialSubject subject;
    if (auto borrow = registry.Resolve<Material>(access, object)) {
        auto pointer = borrow.Value().Get();
        if (!pointer) {
            return Out::Failure(pointer.Error());
        }

        const Material& value = *pointer.Value();
        subject.material_ = Move(borrow.Value());
        subject.graph_ = &value.graph;
        subject.layout_ = &value.layout;
        subject.traits_ = value.traits;
        subject.previewMesh_ = value.preview.mesh.assetId;
        return Out::Success(Move(subject));
    } else if (borrow.Error() != ErrorCode::TypeMismatch) {
        return Out::Failure(borrow.Error());
    }

    auto borrow = registry.Resolve<MaterialFunction>(access, object);
    if (!borrow) {
        return Out::Failure(borrow.Error());
    }

    auto pointer = borrow.Value().Get();
    if (!pointer) {
        return Out::Failure(pointer.Error());
    }

    const MaterialFunction& value = *pointer.Value();
    subject.function_ = Move(borrow.Value());
    subject.kind_ = KindOf(value.usage);
    subject.graph_ = &value.graph;
    subject.layout_ = &value.layout;
    subject.traits_ = MakeFunctionPreviewTraits(value);
    return Out::Success(Move(subject));
}

bool MaterialSubject::HasStaticMeshInput(const NamePool& names) const noexcept {
    if (IsFunctionSubject(kind_)) {
        return true;
    }

    const auto material = material_.Get();
    return material && DeclaresStaticMeshInput(*material.Value(), names);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
