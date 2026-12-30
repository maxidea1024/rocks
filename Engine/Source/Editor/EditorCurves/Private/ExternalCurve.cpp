#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ExternalCurve.h"

#include "CurveCellPart.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <CurveAssets/ColorCurveAsset.generated.h>
#include <CurveAssets/ColorCurveAsset.h>
#include <CurveAssets/ColorCurveSource.generated.h>
#include <CurveAssets/ColorCurveSource.h>
#include <CurveAssets/CurveAsset.generated.h>
#include <CurveAssets/CurveAsset.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <CurveAssets/FloatCurveSource.generated.h>
#include <CurveAssets/FloatCurveSource.h>
#include <CurveAssets/VectorCurveAsset.generated.h>
#include <CurveAssets/VectorCurveAsset.h>
#include <CurveAssets/VectorCurveSource.generated.h>
#include <CurveAssets/VectorCurveSource.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <EditorBackend/AssetEditing/AssetNameChoice.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Inspector/FieldHandle.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

// 명령의 거부도 실패로 본다. 까닭은 Inspector가 이미 적었다.
Result<void> Finished(const Result<CommandResult>& command) noexcept {
    if (!command) {
        return Result<void>::Failure(command.Error());
    }

    if (command.Value().IsSuccess()) {
        return Result<void>::Success();
    }

    const ErrorCode error = command.Value().error;
    return Result<void>::Failure(error != ErrorCode::None ? error : ErrorCode::PermissionDenied);
}

Result<void> CopyChannel(const FieldHandle& source, const CurveCellPart& part,
                         const TangentCurve& channel) noexcept {
    struct Copy {
        const CurveCellPart& part;
        const TangentCurve& channel;
    };

    const Copy copy{.part = part, .channel = channel};
    return Finished(source.EditMember(
        part.member, part.type,
        InspectorMemberEditor::CreateLambda([&copy](void* value, uint32) noexcept {
            using Written = Result<bool>;
            TangentCurve& stored = copy.part.write(value);
            if (stored.IsIdenticalTo(copy.channel)) {
                return Written::Success(false);
            }

            auto copied = stored.TryCopyFrom(copy.channel);
            return copied ? Written::Success(true) : Written::Failure(copied.Error());
        })));
}

Result<void> CopyInside(const FieldHandle& source, Span<const CurveCellPart> parts,
                        const CurveAsset& asset, Allocator& allocator) noexcept {
    if (asset.ChannelCount() != parts.Size()) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    for (usize part = 0; part < parts.Size(); ++part) {
        if (auto copied = CopyChannel(source, parts[part], asset.Channel(part)); !copied) {
            return copied;
        }
    }

    FieldValue none(allocator);
    none.kind = source.Child(ExternalCurveMember).Type().kind;
    const InspectorMemberValue members[] = {{.member = ExternalCurveMember, .value = &none}};
    return Finished(source.SetMembers(members));
}

// 인라인 곡선의 사본을 curves에 성분 차례로 붙인다.
Result<void> ReadInside(const FieldHandle& source, Span<const CurveCellPart> parts,
                        Array<TangentCurve>& curves) noexcept {
    struct Read {
        Array<TangentCurve>& curves;
        const CurveCellPart* part = nullptr;
        Result<void> result = Result<void>::Success();
    };

    Read read{.curves = curves};
    for (const CurveCellPart& part : parts) {
        read.part = &part;
        auto visited = source.VisitMember(
            part.member, part.type,
            InspectorMemberVisitor::CreateLambda([&read](const void* value, uint32) noexcept {
                auto added = read.curves.TryEmplaceBack(read.curves.GetAllocator());
                read.result = added ? added.Value()->TryCopyFrom(read.part->read(value))
                                    : Result<void>::Failure(added.Error());
            }));
        if (!visited) {
            return visited;
        }

        if (!read.result) {
            return Move(read.result);
        }
    }

    return Result<void>::Success();
}

Result<void> FillAsset(const AssetCreateInitArgs& args, Span<const TangentCurve> curves) noexcept {
    EditorPackageSet& packages = args.packages;
    auto writable = packages.Registry().ResolveForWrite<CurveAsset>(packages.Access(), args.object);
    if (!writable) {
        return Result<void>::Failure(writable.Error());
    }

    auto asset = writable.Value().Get();
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    if (asset.Value()->ChannelCount() != curves.Size()) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    for (usize channel = 0; channel < curves.Size(); ++channel) {
        if (auto copied = asset.Value()->MutableChannel(channel).TryCopyFrom(curves[channel]);
            !copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

} // namespace

TypeId ExternalCurveType(TypeId source) noexcept {
    if (source == GeneratedType<FloatCurveSource>::Id()) {
        return ObjectTypeIdOf<FloatCurveAsset>();
    }

    if (source == GeneratedType<VectorCurveSource>::Id()) {
        return ObjectTypeIdOf<VectorCurveAsset>();
    }

    return source == GeneratedType<ColorCurveSource>::Id() ? ObjectTypeIdOf<ColorCurveAsset>()
                                                           : TypeId{};
}

const CurveAsset* FindExternalCurve(const FieldHandle& row, ObjectHandle asset) noexcept {
    EditorAssetSession* assets = row.AssetContext().assets;
    if (assets == nullptr || asset.IsNull()) {
        return nullptr;
    }

    EditorPackageSet& packages = assets->Packages();
    auto borrowed = packages.Registry().Resolve<CurveAsset>(packages.Access(), asset);
    if (!borrowed) {
        return nullptr;
    }

    auto value = borrowed.Value().Get();
    return value ? value.Value() : nullptr;
}

Result<void> ConvertToInternalCurve(const FieldHandle& source, StringView title) noexcept {
    const Span<const CurveCellPart> parts = CurveCellParts(source.Type().type);
    if (parts.IsEmpty() || source.TargetCount() != 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto reference = source.Child(ExternalCurveMember).ReadReference();
    const CurveAsset* asset =
        reference ? FindExternalCurve(source, reference.Value().object) : nullptr;
    if (asset == nullptr) {
        return Result<void>::Failure(reference ? ErrorCode::NotFound : reference.Error());
    }

    if (auto begun = Finished(source.BeginEdit(title)); !begun) {
        return begun;
    }

    Allocator& allocator = source.AssetContext().assets->Packages().Registry().ObjectAllocator();
    auto copied = CopyInside(source, parts, *asset, allocator);
    auto ended = Finished(source.EndEdit(copied.IsOk()));
    return copied ? Move(ended) : Move(copied);
}

Result<void> CreateExternalCurve(const FieldHandle& source, StringView path,
                                 AssetOperationReport& report) noexcept {
    const TypeId type = source.Type().type;
    const Span<const CurveCellPart> parts = CurveCellParts(type);
    if (parts.IsEmpty() || source.TargetCount() != 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    EditorAssetSession* assets = source.AssetContext().assets;
    if (assets == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 만드는 동안에는 다른 객체를 읽지 않는다.
    Array<TangentCurve> curves(assets->Packages().Registry().ObjectAllocator());
    if (auto read = ReadInside(source, parts, curves); !read) {
        return read;
    }

    return assets->CreateAsset(
        path, ExternalCurveType(type),
        AssetCreateInitializer::CreateLambda([&curves](const AssetCreateInitArgs& args) noexcept {
            return FillAsset(args, curves.View());
        }),
        report, AssetNameChoice::Exact);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
