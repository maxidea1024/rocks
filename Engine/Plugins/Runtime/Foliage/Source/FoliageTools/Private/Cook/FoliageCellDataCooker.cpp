#include <Base/Compiler.h>

#include <FoliageTools/Cook/FoliageCellDataCooker.h>

#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Collision/CollisionProfileTable.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellActor.generated.h>
#include <Foliage/Cells/FoliageCellActor.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Cells/FoliageCookedCellData.h>
#include <Foliage/Cells/FoliageEditDataFormat.h>
#include <Foliage/Cells/FoliageVariation.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/FoliageType.generated.h>
#include <Foliage/FoliageType.h>
#include <Foliage/FoliageTypeActor.generated.h>
#include <Foliage/FoliageTypeActor.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TargetProfiles/TargetProfile.h>

// 식생 칸 쿠커(Docs/Design/Foliage 8.8절).
namespace rocks {

namespace {

constexpr LogCategory LogFoliageCook{"FoliageCook"};

// 노드를 빌려 use(const FoliageCellComponent&, IntVec2 cell)를 부른다. 칸 액터가 아닌 액터에 달린
// 컴포넌트의 칸 번호는 (0, 0)이다(FoliageWorldSubsystem과 같다).
template <class Use>
Result<void> WithFoliageCell(const LevelComponentCookInput& input, Use&& use) noexcept {
    auto borrowed = input.registry->Resolve<FoliageCellComponent>(input.access, input.node);
    auto component = borrowed ? borrowed.Value().Get()
                              : Result<FoliageCellComponent*>::Failure(borrowed.Error());
    if (!component) {
        return Result<void>::Failure(component.Error());
    }

    // GetOwner는 World에 든 뒤에야 채워지므로 Registry의 outer를 쓴다.
    auto outer = input.registry->GetOuter(input.access, input.node);
    if (!outer) {
        return Result<void>::Failure(outer.Error());
    }

    auto owner = input.registry->Resolve<FoliageCellActor>(input.access, outer.Value());
    auto actor = owner ? owner.Value().Get() : Result<FoliageCellActor*>::Failure(owner.Error());
    if (!actor && actor.Error() != ErrorCode::TypeMismatch) {
        return Result<void>::Failure(actor.Error());
    }

    const IntVec2 cell = actor ? actor.Value()->cell : IntVec2{};
    return use(static_cast<const FoliageCellComponent&>(*component.Value()), cell);
}

// 에셋의 지문을 쓴다. 색인에 없으면 그 사실을 쓴다(나중에 생기면 키가 바뀐다).
void WriteFoliageTypeKey(NuggetKeyWriter& writer, const AssetIndex& index,
                         const AssetId& type) noexcept {
    writer.WriteGuid(type.value);
    auto entry = index.FindById(type);
    writer.WriteBool(entry.IsOk());
    if (entry) {
        writer.WriteDigest(entry.Value()->fingerprint.digest);
    }
}

#if ROCKS_WITH_EDITOR_DATA

// 색인에 있는 식생 타입인지다. 지워졌거나 다른 에셋으로 바뀌었으면 거짓이다.
bool IsCookedFoliageType(const LevelComponentCookInput& input, const AssetId& type) noexcept {
    auto entry = input.index->FindById(type);
    if (!entry) {
        return false;
    }

    auto derived =
        input.registry->Types().IsA(entry.Value()->type, GeneratedType<FoliageType>::Id());
    return derived && derived.Value();
}

// 타입 에셋을 열어 read(const Type&)의 답을 준다. 오류: 패키지를 열거나 읽지 못함.
template <class Type, class Read>
Result<bool> AskFoliageType(CookContext& context, const AssetId& type, Read&& read) noexcept {
    using Out = Result<bool>;
    if (context.dependencies == nullptr || context.registry == nullptr) {
        return Out::Failure(ErrorCode::NotReady);
    }

    auto package = context.dependencies->Open(type, context.failure);
    if (!package) {
        return Out::Failure(package.Error());
    }

    ObjectAccessScope scope(context.access);
    auto asset = context.registry->FindChild(context.access, package.Value(), StringView());
    if (!asset) {
        return Out::Failure(asset.Error());
    }

    auto borrowed = context.registry->Resolve<Type>(context.access, asset.Value());
    auto found = borrowed ? borrowed.Value().Get() : Result<Type*>::Failure(borrowed.Error());
    return found ? Out::Success(read(static_cast<const Type&>(*found.Value())))
                 : Out::Failure(found.Error());
}

// Actor를 놓는 타입인지다. 게임에는 레벨의 Actor만 있으므로 인스턴스를 쓰지 않는다. 답은 타입
// 에셋의 값이고, 그 지문이 이 칸의 키에 들어 있다(WriteFoliageTypeKey).
Result<bool> PlacesFoliageActors(CookContext& context, const LevelComponentCookInput& input,
                                 const AssetId& type) noexcept {
    auto entry = input.index->FindById(type);
    if (!entry || entry.Value()->type != GeneratedType<FoliageTypeActor>::Id()) {
        return Result<bool>::Success(false);
    }

    return AskFoliageType<FoliageTypeActor>(
        context, type, [](const FoliageTypeActor& value) noexcept { return value.PlacesActors(); });
}

// 전용 서버에 필요 없는 타입인지다. 충돌이 확실히 꺼져 있고 길찾기에도 늘 들지는 않는다.
Result<bool> IsUnusedByServer(CookContext& context, const AssetId& type) noexcept {
    return AskFoliageType<FoliageType>(context, type, [](const FoliageType& value) noexcept {
        return value.navigationGeometryExport != NavigationGeometryExport::Always &&
               IsCollisionSurelyOff(value.collisionProfileName.View(),
                                    value.bodySettings.collisionEnabled);
    });
}

// 편집 행을 읽는다. 바닥과 볼륨의 번호는 쿠킹에 쓰지 않으므로 보지 않는다.
Result<Array<FoliageEditBlock>> ReadFoliageEditBlocks(const LevelComponentCookInput& input,
                                                      usize typeCount) noexcept {
    if (input.row->bytes.IsEmpty()) {
        return typeCount == 0 ? Result<Array<FoliageEditBlock>>::Success(
                                    Array<FoliageEditBlock>(FoliageAllocator()))
                              : Result<Array<FoliageEditBlock>>::Failure(ErrorCode::CorruptData);
    }

    return FoliageEditDataFormat::TryRead(input.row->bytes, typeCount, FoliageInstance::NoBase,
                                          FoliageInstance::NoVolume);
}

// 정렬할 자리 하나다.
struct FoliageCookOrder {
    uint32 code = 0;
    uint32 index = 0;
};

// 16 bit의 사이마다 0을 넣는다.
uint32 SpreadFoliageBits(uint32 value) noexcept {
    value = (value | (value << 8)) & 0x00ff00ffu;
    value = (value | (value << 4)) & 0x0f0f0f0fu;
    value = (value | (value << 2)) & 0x33333333u;
    return (value | (value << 1)) & 0x55555555u;
}

uint32 FoliageMortonAxis(float value, float minimum, float maximum) noexcept {
    // 폭이 0이면 모두 0이다. float 둘의 차가 넘칠 수 있어 double로 뺀다.
    const double width = static_cast<double>(maximum) - minimum;
    return width > 0.0
               ? static_cast<uint32>((static_cast<double>(value) - minimum) / width * 65535.0)
               : 0u;
}

// 묶음의 인스턴스를 놓인 자리(x, y)의 Morton 순서로 담는다. 같으면 식생 번호 순이다.
Result<void> CookFoliageBlock(const FoliageEditBlock& block, const AssetId& type, IntVec2 cell,
                              FoliageCookedBlock& out) noexcept {
    const Array<FoliageInstance>& instances = block.instances;
    Array<FoliageCookOrder> order(FoliageAllocator());
    if (auto reserved = order.TryReserve(instances.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = out.instances.TryReserve(instances.Size()); !reserved) {
        return reserved;
    }

    if (instances.IsEmpty()) {
        return Result<void>::Success();
    }

    Vector3<float> low = instances[0].position;
    Vector3<float> high = low;
    for (const FoliageInstance& instance : instances) {
        low.x = math::Min(low.x, instance.position.x);
        low.y = math::Min(low.y, instance.position.y);
        high.x = math::Max(high.x, instance.position.x);
        high.y = math::Max(high.y, instance.position.y);
    }

    for (usize index = 0; index < instances.Size(); ++index) {
        const Vector3<float>& position = instances[index].position;
        const uint32 x = SpreadFoliageBits(FoliageMortonAxis(position.x, low.x, high.x));
        const uint32 y = SpreadFoliageBits(FoliageMortonAxis(position.y, low.y, high.y));
        (void)order.TryPushBack(FoliageCookOrder{x | (y << 1), static_cast<uint32>(index)});
    }

    // 편집 인스턴스는 식생 번호 순이라 index가 곧 그 순서다.
    algo::Sort(
        order.View(), [](const FoliageCookOrder& left, const FoliageCookOrder& right) noexcept {
            return left.code != right.code ? left.code < right.code : left.index < right.index;
        });
    for (const FoliageCookOrder& at : order) {
        const FoliageInstance& instance = instances[at.index];
        (void)out.instances.TryPushBack(FoliageCookedInstance::Of(
            FoliagePlacedInstance{.position = instance.position,
                                  .rotation = instance.rotation,
                                  .scale = instance.scale,
                                  .variation = FoliageVariation::Of(cell, type, instance.id)}));
    }

    return Result<void>::Success();
}

Result<void> CookFoliageCell(CookContext& context, const LevelComponentCookInput& input,
                             const FoliageCellComponent& component, IntVec2 cell,
                             Array<uint8>& out) noexcept {
    const Span<const SoftObjectRef<FoliageType>> types = component.Types();
    auto read = ReadFoliageEditBlocks(input, types.Size());
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const Array<FoliageEditBlock>& edit = read.Value();
    Array<FoliageCookedBlock> blocks(FoliageAllocator());
    if (auto resized = blocks.TryResize(types.Size()); !resized) {
        return resized;
    }

    const bool isServer = context.profile != nullptr && context.profile->graphicsBackends.IsEmpty();
    bool needsRow = false;
    for (usize index = 0; index < edit.Size(); ++index) {
        if (edit[index].instances.IsEmpty()) {
            continue;
        }

        const AssetId& type = types[index].asset;
        if (!IsCookedFoliageType(input, type)) {
            // 빈 묶음뿐이어도 행을 남긴다. ReportCooked가 행이 있을 때만 불린다.
            needsRow = true;
            continue;
        }

        auto isActor = PlacesFoliageActors(context, input, type);
        if (!isActor) {
            return Result<void>::Failure(isActor.Error());
        }

        if (isActor.Value()) {
            continue;
        }

        if (isServer) {
            auto unused = IsUnusedByServer(context, type);
            if (!unused) {
                return Result<void>::Failure(unused.Error());
            }

            if (unused.Value()) {
                continue;
            }
        }

        needsRow = true;
        if (auto cooked = CookFoliageBlock(edit[index], type, cell, blocks[index]); !cooked) {
            return cooked;
        }
    }

    return needsRow ? FoliageCookedCellData::TryWrite(blocks.View(), out) : Result<void>::Success();
}

Result<void> ReportMissingFoliageTypes(CookContext& context, const LevelComponentCookInput& input,
                                       const FoliageCellComponent& component,
                                       IntVec2 cell) noexcept {
    const Span<const SoftObjectRef<FoliageType>> types = component.Types();
    auto read = ReadFoliageEditBlocks(input, types.Size());
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const AssetId level = context.entry != nullptr ? context.entry->id : AssetId{};
    for (usize index = 0; index < read.Value().Size(); ++index) {
        const usize count = read.Value()[index].instances.Size();
        const AssetId& type = types[index].asset;
        if (count == 0 || IsCookedFoliageType(input, type)) {
            continue;
        }

        Log::Warning(LogFoliageCook,
                     "Level {Level} has {Count} instances of foliage type {Type} in cell ({X}, "
                     "{Y}), but the project has no such foliage type; the cooked game will not "
                     "have them",
                     level, count, type, cell.x, cell.y);
        if (context.warnings == nullptr) {
            continue;
        }

        CookDiagnostic warning;
        warning.code = AssetDiagnosticCode::MissingDependency;
        warning.warning = true;
        warning.asset = level;
        warning.related = type;
        if (auto pushed = context.warnings->TryPushBack(warning); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

#endif

} // namespace

Result<void> FoliageCellDataCooker::WriteLevelKey(NuggetKeyWriter& writer, const AssetIndexEntry&,
                                                  const AssetIndex&) const noexcept {
    writer.WriteU32(FoliageCookedCellData::Version);
    return writer.Error();
}

Result<void> FoliageCellDataCooker::WriteEmbeddedLevelKey(NuggetKeyWriter& writer,
                                                          const AssetIndexEntry& embedded,
                                                          const AssetIndex& index) const noexcept {
    // 색인만으로는 파생 타입을 알 수 없으므로 식생 플러그인의 타입인지 가리지 않고 Soft 의존을
    // 모두 쓴다.
    for (const PackageDependencyEntry& dependency : embedded.dependencies) {
        if (dependency.kind == PackageDependencyKind::Soft) {
            WriteFoliageTypeKey(writer, index, dependency.asset);
        }
    }

    return writer.Error();
}

Result<void>
FoliageCellDataCooker::WriteComponentKey(NuggetKeyWriter& writer,
                                         const LevelComponentCookInput& input) const noexcept {
    return WithFoliageCell(input,
                           [&](const FoliageCellComponent& component, IntVec2 cell) noexcept {
                               writer.WriteI64(cell.x);
                               writer.WriteI64(cell.y);
                               writer.WriteList(component.Types().Size());
                               for (const SoftObjectRef<FoliageType>& type : component.Types()) {
                                   WriteFoliageTypeKey(writer, *input.index, type.asset);
                               }

                               return writer.Error();
                           });
}

Result<void> FoliageCellDataCooker::CookComponent(CookContext& context,
                                                  const LevelComponentCookInput& input,
                                                  Array<uint8>& out) const noexcept {
#if ROCKS_WITH_EDITOR_DATA
    return WithFoliageCell(input,
                           [&](const FoliageCellComponent& component, IntVec2 cell) noexcept {
                               return CookFoliageCell(context, input, component, cell, out);
                           });
#else
    // 쿠킹은 편집 데이터를 읽는 도구 빌드에서만 돈다.
    (void)context;
    (void)input;
    (void)out;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

Result<void> FoliageCellDataCooker::ReportCooked(CookContext& context,
                                                 const LevelComponentCookInput& input,
                                                 Span<const uint8>) const noexcept {
#if ROCKS_WITH_EDITOR_DATA
    return WithFoliageCell(input,
                           [&](const FoliageCellComponent& component, IntVec2 cell) noexcept {
                               return ReportMissingFoliageTypes(context, input, component, cell);
                           });
#else
    (void)context;
    (void)input;
    return Result<void>::Success();
#endif
}

} // namespace rocks
