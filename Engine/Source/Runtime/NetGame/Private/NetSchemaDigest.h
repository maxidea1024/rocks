#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/TypeSchema.h>
#include <NetBase/NetMemory.h>
#include <NetSession/NetSessionMessages.h>

namespace rocks {
class ObjectRegistry;
class TypeRegistry;
} // namespace rocks

namespace rocks::net {

class NetSchemaTable;

// 복제하는 타입 하나의 해시다. 보내는 형식과 기본값을 덮는다.
struct NetTypeHash {
    TypeId type;
    ContentHash hash;
};

// 두 쪽이 같은 타입을 같은 형식과 같은 기본값으로 복제하는지 견주는
// 해시다(Docs/Design/GameNetworking 6.69절). 표가 있어야 만들지만 표를 쥐지 않는다. 그래서
// 접속하는 동안 모듈을 내릴 수 있다.
//
// 사용 예:
//   NetSchemaDigest digest;
//   if (auto made = digest.TryBuild(engine.Objects()); !made) { return made; }
//   request.schemaHash = digest.Hash();
class ROCKS_NETGAME_API NetSchemaDigest {
public:
    // 지금 등록된 타입으로 표를 만들어 구하고 표는 버린다. World가 없을 때 쓴다. 오류:
    // NetReplicatedTypes::TryBuild와 아래 함수의 것.
    Result<void> TryBuild(ObjectRegistry& objects) noexcept;

    // table은 objects의 타입으로 만든 것이다. 앞의 것을 버리고 만들며, 실패하면 비어 있다. 표의
    // 클래스마다 생성자와 InitSubobjectDefaults를 돌려 처음 값을 구한다. 객체는 등록하지 않고 곧
    // 없앤다. 오류: 돌릴 때마다 값이 다른 클래스가 있으면 InvalidArgument(이름을 로그에 남긴다),
    // 기본값을 읽다 난 일시 오류, OutOfMemory.
    Result<void> TryBuild(ObjectRegistry& objects, const NetSchemaTable& table) noexcept;

    const NetSessionHash& Hash() const noexcept {
        return hash_;
    }

    // 표의 클래스와 입력 struct다. 타입 ID 순이다.
    Span<const NetTypeHash> Types() const noexcept {
        return types_.View();
    }

    // 이것에서 now로 바뀐 타입을 "added A, changed B"처럼 적는다. 많으면 앞의 것만 적고 나머지는
    // 수로 적는다. 이름은 names에서 찾고, 등록이 풀렸으면 ID로 적는다. 오류: out의 것.
    Result<void> DescribeChanges(const NetSchemaDigest& now, TypeRegistry& names,
                                 StringBuilderBase& out) const noexcept;

private:
    Array<NetTypeHash> types_{NetAllocator()};
    NetSessionHash hash_;
};

} // namespace rocks::net
