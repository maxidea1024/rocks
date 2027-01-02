#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <LevelAssetsEditor/SavedInstanceGroup.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

// 컴포넌트가 저장한 자료에서 인스턴스를 얻는 계약이다(Docs/Design/Ignis 14.8.11절). 식생의 칸
// 컴포넌트처럼 자료만 저장하고 화면의 메시는 저장하지 않는 액터로 만드는 타입이 쓴다. 조명 굽기와
// HLOD가 그 인스턴스를 메시로 받는다.
namespace rocks {

class EditorPackageSet;
class World;

// 읽을 컴포넌트와 그것이 있는 곳이다. 모두 부르는 동안 유효하고 null이 아니다.
struct SavedInstanceInput {
    World* world = nullptr;
    ObjectHandle component{};
    // 타입 에셋은 화면의 사본이 아니라 여기서 연다. 그래야 저장하지 않은 편집도 보인다. 연 패키지는
    // 부르는 쪽이 닫으므로 소스는 부름 사이에 그 객체를 쥐지 않는다.
    EditorPackageSet* packages = nullptr;
};

// 컴포넌트 하나의 묶음 전부다.
struct SavedInstanceGroups {
    explicit SavedInstanceGroups(Allocator& allocator) noexcept
        : groups(allocator), dependencies(allocator) {
    }

    Array<SavedInstanceGroup> groups;
    // 묶음의 값을 얻으려고 본 에셋이다. 읽지 못한 것과 쓰지 않기로 한 것도 넣는다: 그것을 고치면
    // 묶음이 달라질 수 있다.
    Array<AssetId> dependencies;
};

// 묶음 하나의 구간이다. 두 배열의 수가 같다.
struct SavedInstances {
    explicit SavedInstances(Allocator& allocator) noexcept : ids(allocator), transforms(allocator) {
    }

    // 자료에 저장된 인스턴스 번호다. 커지는 순서이고 겹치지 않는다. 하나를 지워도 나머지의 번호는
    // 그대로다.
    Array<uint32> ids;
    // 컴포넌트 공간의 변환이다.
    Array<Transform> transforms;
};

// 컴포넌트 타입 하나의 인스턴스를 내는 쪽이다. SavedInstanceSourceRegistry에 타입과 함께 넣는다.
// 소스는 상태를 갖지 않으며, World를 소유한 스레드에서만 불린다.
//
// 사용 예(구현):
//   class MySource final : public SavedInstanceSource {
//       Result<void> ListGroups(const SavedInstanceInput& input,
//                               SavedInstanceGroups& out) const noexcept override;
//       Result<void> ReadInstances(const SavedInstanceInput& input, const SavedInstanceGroup&
//       group,
//                                  uint32 first, uint32 count,
//                                  SavedInstances& out) const noexcept override;
//   };
class SavedInstanceSource {
public:
    virtual ~SavedInstanceSource() = default;

    // 컴포넌트의 묶음을 모두 낸다. Movable이거나 그림자를 끈 것, 게임에서 줄어드는 것도 낸다.
    // 무엇을 쓸지는 부르는 쪽이 묶음의 깃발로 정한다. out은 빈 채로 온다. 읽지 못하거나 값이 틀린
    // 에셋은 진단을 남기고 그 묶음만 뺀다. 오류(할당 실패 등)면 out을 쓰지 않는다.
    virtual Result<void> ListGroups(const SavedInstanceInput& input,
                                    SavedInstanceGroups& out) const noexcept = 0;

    // ListGroups가 낸 group의 [first, first + count)를 out에 쓴다(앞 내용을 비운다). 오류: 목록을
    // 얻은 뒤 자료가 바뀌었으면 NotReady(목록부터 다시 얻는다), 범위가 group.count를 넘으면
    // InvalidArgument, 할당 실패.
    virtual Result<void> ReadInstances(const SavedInstanceInput& input,
                                       const SavedInstanceGroup& group, uint32 first, uint32 count,
                                       SavedInstances& out) const noexcept = 0;
};

} // namespace rocks
