#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <World/ComponentAssetBoundsSource.h>

namespace rocks {

class Allocator;
class AssetTypeHookTable;
class ObjectRegistry;
struct AssetBoundsHook;
struct ObjectAccessContext;

// 아직 읽지 않은 메시와 글꼴의 크기를 에셋 패키지에서 읽는다(Docs/Design/WorldStreaming 2.5.1절).
// 처음에는 물어 온 에셋을 모으기만 하고(늘 거짓), Read 뒤에는 읽은 값을 준다. 그래서 두 번 묻는다.
// 에디터와 도구에서 World의 물체 크기를 빠짐없이 셀 때 쓴다.
//
// 사용 예:
//   AssetBoundsReader reader(allocator);
//   ComponentBounds bounds;
//   (void)component.TryWorldBoundsFromAssets(reader, bounds);          // 1. 모은다
//   ... World::With를 끝낸다 ...
//   if (auto read = reader.Read(packages, packages.Hooks()); !read) {  // 2. 읽는다
//       return read;
//   }
//   if (!component.TryWorldBoundsFromAssets(reader, bounds)) {         // 3. 다시 묻는다
//       bounds = component.Bounds();
//   }
//
// 스레드: 패키지 집합의 게임 스레드 전용이다.
class ROCKS_LEVELASSETSEDITOR_API AssetBoundsReader final : public ComponentAssetBoundsSource {
public:
    explicit AssetBoundsReader(Allocator& allocator) noexcept
        : allocator_(allocator), rows_(allocator) {
    }

    bool Find(const AssetId& asset, ComponentBounds& local) noexcept override;
    const AssetBoundsData* FindData(const AssetId& asset, TypeId type) noexcept override;

    // 모으는 동안의 할당 실패다.
    Result<void> GatherResult() const noexcept;

    // 모은 에셋을 한 번씩 열어 크기를 읽고, 새로 연 패키지를 닫는다. hooks에 크기를 읽는
    // 확장(AssetBoundsExtension, AssetBoundsDataExtension)이 없는 타입과 열지 못한 에셋은 모르는 채
    // 둔다. World 객체를 빌리지 않은 자리에서 한 번만 부른다. 오류: 모으는 동안이나 읽는 동안의
    // 할당 실패, 새로 연 패키지를 닫지 못함.
    Result<void> Read(EditorPackageSet& packages, const AssetTypeHookTable* hooks) noexcept;

    // 크기를 알아내지 못한 에셋의 수와 그 첫 번째다. Read 뒤에 부른다.
    struct Missing {
        usize count = 0;
        AssetId first;
        // first를 읽지 못한 까닭이다.
        ErrorCode error = ErrorCode::None;
    };

    Missing FindMissing() const noexcept;

private:
    struct Row {
        AssetId asset;
        // 에셋의 타입이다(data를 물은 타입과 견준다).
        TypeId type{};
        ComponentBounds bounds;
        // 크기를 셈할 값이다. 상자로 답하는 타입이면 null이다.
        SharedPtr<const AssetBoundsData> data;
        bool hasBounds = false;
        // 읽지 못한 까닭이다(진단용).
        ErrorCode error = ErrorCode::None;
    };

    // 모으는 동안에는 asset을 더하고 null이다.
    const Row* FindRow(const AssetId& asset) noexcept;
    // 한 에셋을 읽는다. 할당 실패만 오류이고, 그 밖의 실패는 row에 남긴다.
    Result<void> ReadRow(EditorPackageSet& packages, const AssetTypeHookTable* hooks,
                         Row& row) noexcept;
    Result<void> ReadExtensions(EditorPackageSet& packages, const AssetTypeHookTable* hooks,
                                Row& row) noexcept;
    Result<void> ReadBox(const AssetBoundsHook& hook, ObjectRegistry& registry,
                         const ObjectAccessContext& access, ObjectHandle object, Row& row) noexcept;

    Allocator& allocator_;
    // Read 뒤에는 에셋 id 순이고 중복이 없다.
    Array<Row> rows_;
    bool gathering_ = true;
    bool failed_ = false;
};

} // namespace rocks
