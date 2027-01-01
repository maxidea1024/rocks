#include "LevelEmbedCook.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelBody.h>
#include <LevelAssets/LevelComponentTable.h>

// 레벨 쿠킹이 함께 싣는 다른 레벨을 에디터 패키지에서 읽는다.
namespace rocks::level_detail {

namespace level_embed_source {

Result<void> CopySource(const LevelAsset& level, bool cookComponents, LevelEmbedSource& source,
                        Array<LevelComponentData>& componentRows) noexcept {
    auto stored = source.context.bulkSource->ReadBulk(level.body);
    if (!stored) {
        return Result<void>::Failure(stored.Error());
    }

    auto bytes = DecodeWorldBodyBytes(level.bodyCodec, level.bodyRawBytes, MaxLevelBodyBytes,
                                      stored.Value(), source.body);
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    // 압축하지 않은 본문은 저장소의 span이라 다음 읽기까지만 산다.
    if (bytes.Value().Data() != source.body.Data()) {
        source.body.Clear();
        if (auto copied = source.body.TryAppend(bytes.Value()); !copied) {
            return copied;
        }
    }

    componentRows.Clear();
    if (cookComponents) {
        if (auto copied = CopyLevelComponentRows(level.componentData.View(), componentRows);
            !copied) {
            return copied;
        }
    } else {
        NoteUncookedLevelComponentTypes(source.context, level.componentData.View());
    }

    for (const LevelEntityLevel& row : level.entityLevels) {
        LevelEntityLevel copy(componentRows.GetAllocator());
        copy.entity = row.entity;
        if (auto assigned = copy.level.TryAssign(row.level); !assigned) {
            return assigned;
        }

        if (auto pushed = source.entities.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }
    }

    for (const WorldBodySubobject& row : level.bodySubobjects) {
        if (auto pushed = source.subobjects.TryPushBack(row); !pushed) {
            return pushed;
        }
    }

    for (const WorldBodyType& row : level.bodyTypes) {
        if (auto pushed = source.types.TryPushBack(row); !pushed) {
            return pushed;
        }
    }

#if ROCKS_WITH_EDITOR_DATA
    if (auto copied = source.embedded.TryAppend(level.embeddedLevels.View()); !copied) {
        return copied;
    }

    if (auto copied = source.standalone.TryAppend(level.standaloneLevels.View()); !copied) {
        return copied;
    }

    return CopyStreamingDescriptors(level.streamingDescriptors.View(), source.descriptors);
#else
    return Result<void>::Success();
#endif
}

} // namespace level_embed_source

Result<void> ReadLevelEmbedSource(AssetId level, bool cookComponents, LevelEmbedSource& source,
                                  Array<LevelComponentData>& componentRows,
                                  AssetDiagnostic& opened) noexcept {
    CookContext& context = source.context;
    if (context.index == nullptr || context.dependencies == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto indexed = context.index->FindById(level);
    if (!indexed) {
        return Result<void>::Failure(indexed.Error());
    }

    context.entry = indexed.Value();
    // 레벨 에셋은 편집기 패키지 Registry에 있다.
    ObjectAccessScope scope(context.access);
    auto package = context.dependencies->Open(level, &opened);
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    opened.code = AssetDiagnosticCode::CorruptPackage;
    context.package = package.Value();
    context.bulkSource = context.dependencies->BulkSource(level);
    if (context.bulkSource == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto asset = context.registry->FindChild(context.access, package.Value(), StringView());
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    auto borrowed = context.registry->Resolve<LevelAsset>(context.access, asset.Value());
    if (!borrowed) {
        opened.code = AssetDiagnosticCode::TypeMismatch;
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    return value ? level_embed_source::CopySource(*value.Value(), cookComponents, source,
                                                  componentRows)
                 : Result<void>::Failure(value.Error());
}

} // namespace rocks::level_detail
