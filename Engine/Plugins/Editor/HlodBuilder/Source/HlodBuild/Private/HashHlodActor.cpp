#include <HlodBuild/HashHlodActor.h>

#include <ContentHashing/ContentHasher.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Hlod/HlodActor.generated.h>
#include <Hlod/HlodActor.h>
#include <HlodBuild/HlodAssetHashes.h>
#include <Object/FieldCodecHooks.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <World/World.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks {

namespace {

struct NamedComponent {
    explicit NamedComponent(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    ObjectHandle component;
};

// Component가 가리키는 에셋을 온 차례로 모은다.
class AssetUseHooks final : public FieldCodecHooks {
public:
    explicit AssetUseHooks(Array<AssetId>& assets) noexcept : assets_(assets) {
    }

    Result<void> CollectSoftReference(const SoftReferenceInfo& info) noexcept override {
        return info.asset.IsNull() ? Result<void>::Success() : assets_.TryPushBack(info.asset);
    }

private:
    Array<AssetId>& assets_;
};

// 이 Actor의 Component를 차례의 번호로 적는다. 0은 null이다.
Result<uint32> NumberComponent(ObjectHandle target, bool, void* user) noexcept {
    if (target.IsNull()) {
        return Result<uint32>::Success(0);
    }

    const auto& components = *static_cast<const Array<NamedComponent>*>(user);
    for (usize index = 0; index < components.Size(); ++index) {
        if (components[index].component == target) {
            return Result<uint32>::Success(static_cast<uint32>(index) + 1);
        }
    }

    return Result<uint32>::Failure(ErrorCode::InvalidArgument);
}

// 이름 차례로 늘어놓는다. 저장했다 열어도 같다.
Result<void> ListComponents(Allocator& allocator, World& world, ObjectHandle actor,
                            Array<NamedComponent>& out) noexcept {
    Array<ObjectHandle> components(allocator);
    auto read = world.With<HlodActor>(actor, [&components](HlodActor& value) noexcept {
        return components.TryAppend(value.Components());
    });
    if (!read) {
        return read;
    }

    for (const ObjectHandle component : components) {
        NamedComponent named(allocator);
        named.component = component;
        if (auto got = world.Objects().GetName(world.Access(), component, named.name); !got) {
            return got;
        }

        if (auto added = out.TryPushBack(Move(named)); !added) {
            return added;
        }
    }

    algo::Sort(out.View(), [](const NamedComponent& left, const NamedComponent& right) noexcept {
        return StringView::CompareBytes(left.name.View(), right.name.View()) < 0;
    });
    return Result<void>::Success();
}

// 길이를 앞에 적어 이웃한 값과 섞이지 않게 한다.
void HashBytes(ContentHasher& hasher, Span<const uint8> bytes) noexcept {
    uint8 size[sizeof(uint64)];
    for (usize index = 0; index < sizeof(uint64); ++index) {
        size[index] = static_cast<uint8>(static_cast<uint64>(bytes.Size()) >> (index * 8));
    }

    hasher.Update(Span<const uint8>(size));
    hasher.Update(bytes);
}

} // namespace

Result<ContentHash> HashHlodActor(Allocator& allocator, World& world, ObjectHandle actor,
                                  HlodAssetHashes& hashes) noexcept {
    using Out = Result<ContentHash>;
    Array<NamedComponent> components(allocator);
    if (auto listed = ListComponents(allocator, world, actor, components); !listed) {
        return Out::Failure(listed.Error());
    }

    Array<AssetId> assets(allocator);
    AssetUseHooks hooks(assets);
    ObjectRecordReferences references;
    references.number = &NumberComponent;
    references.user = &components;
    ObjectRecordOptions options;
    options.hooks = &hooks;
    ContentHasher hasher;
    for (const NamedComponent& each : components) {
        const StringView name = each.name.View();
        HashBytes(hasher,
                  Span<const uint8>(reinterpret_cast<const uint8*>(name.Data()), name.ByteCount()));
        assets.Clear();
        auto record = EncodeObjectRecord(allocator, world.Objects(), world.Access(), each.component,
                                         references, options);
        if (!record) {
            return Out::Failure(record.Error());
        }

        HashBytes(hasher, record.Value().View());

        // root와 틀은 메시가 없다.
        AssetId mesh;
        if (auto type = world.Objects().AcquireType(world.Access(), each.component);
            type && type.Value().IsNativeA(NativeTypeKey<StaticMeshComponent>())) {
            auto read = world.With<StaticMeshComponent>(
                each.component, [&mesh](const StaticMeshComponent& value) noexcept {
                    mesh = value.GetStaticMesh().asset;
                });
            if (!read) {
                return Out::Failure(read.Error());
            }
        }

        for (const AssetId& asset : assets) {
            auto content = asset == mesh ? hashes.Mesh(asset) : hashes.Material(asset);
            if (!content) {
                return content;
            }

            hasher.Update(Span<const uint8>(GuidBytes(asset.value).View()));
            hasher.Update(Span<const uint8>(content.Value().bytes));
        }
    }

    return Out::Success(hasher.Finish());
}

} // namespace rocks
