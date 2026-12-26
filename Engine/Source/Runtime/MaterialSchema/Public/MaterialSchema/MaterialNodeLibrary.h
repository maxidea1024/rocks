#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <MaterialSchema/MaterialNodeGroup.h>
#include <MaterialSchema/MaterialNodeRegistration.h>
#include <MaterialSchema/MaterialNodeSnapshot.h>
#include <Platform/Sync.h>

// 머티리얼 노드의 등록 라이브러리다(Docs/Design/Terrain 14.6.1절). 엔진 노드에 모듈이 내놓는 노드를
// 더하고, 읽는 쪽(번역, 쿠킹, 에셋 참조 수집, 에디터)에는 바뀌지 않는 스냅숏을 준다.
//
// 노드를 등록하는 모듈은 이 클래스가 아니라 MaterialCompiler의 RegisterMaterialNodes를 쓴다(정의와
// lowering의 짝을 함께 검사한다).
//
// 사용 예(읽는 쪽 — 일 하나를 시작할 때 한 번):
//   auto nodes = MaterialNodeLibrary::Get().Current();
//   if (!nodes) { return Result<void>::Failure(nodes.Error()); }
//   ... // 끝날 때까지 *nodes.Value()만 읽는다
//
// 스레드: Current와 Revision은 어느 스레드에서나 부른다. 등록과 해제는 한 스레드(모듈을 올리고
// 내리는 스레드)에서 한다.
namespace rocks::material {

class MaterialNodeLibraryListener;

class ROCKS_MATERIALSCHEMA_API MaterialNodeLibrary {
public:
    // 시험용으로 따로 만들 수 있다. 엔진은 Get만 쓴다. allocator는 여러 스레드에서 쓸 수 있어야
    // 하고, 라이브러리와 만들어 준 스냅숏보다 오래 살아야 한다.
    explicit MaterialNodeLibrary(Allocator& allocator) noexcept;
    ~MaterialNodeLibrary() noexcept;

    MaterialNodeLibrary(const MaterialNodeLibrary&) = delete;
    MaterialNodeLibrary& operator=(const MaterialNodeLibrary&) = delete;

    // 프로세스의 라이브러리다.
    static MaterialNodeLibrary& Get() noexcept;

    // 지금 등록된 노드의 스냅숏이다. 등록이 바뀌지 않았으면 같은 객체를 준다. 오류: 할당 실패
    // (등록은 그대로이고 다시 부를 수 있다).
    Result<SharedPtr<const MaterialNodeSnapshot>> Current() noexcept;

    // 등록이나 해제가 있을 때마다 오르는 번호다.
    uint64 Revision() const noexcept;

    // 묶음을 더한다. 실패하면 아무것도 바뀌지 않는다. 오류:
    // - InvalidArgument: 이름이나 정의가 비었음, 정의가 MaterialNodeCatalog::Register의 정의 검사를
    //   지나지 못함, 종류 이름의 접두사가 "Material."임(엔진 노드 전용), 묶음 안 종류 이름 중복.
    // - InvalidArgument(사용자 출력): 정의에 없는 종류, 한 종류에 출력 둘, 이름이나 defineName이
    //   숫자로 끝나지 않는 식별자가 아님, 묶음 안 이름 중복, 노드의 입력 핀과 출력 입력이 하나씩
    //   맞지 않음, 노드에 출력 핀이 있음, 성분 수가 1–4가 아님, normalRoot(엔진 노드 전용).
    // - AlreadyExists: 다른 묶음에 같은 종류 이름, 사용자 출력 이름 또는 defineName이 있음(ASCII
    //   대소문자를 구분하지 않는다).
    // - 할당 실패.
    Result<MaterialNodeRegistration> Register(MaterialNodeGroup group) noexcept;

private:
    friend class MaterialNodeRegistration;
    friend class MaterialNodeLibraryListener;

    struct Entry {
        uint64 id = 0;
        MaterialNodeGroup group;
    };

    void Unregister(uint64 id) noexcept;
    // revision을 올리고 만들어 둔 스냅숏을 놓는다(mutex_를 쥔 채 부른다). 놓은 스냅숏은 돌려주어
    // lock 밖에서 없앤다(lease를 돌려주는 콜백이 lock 안에서 돌지 않게 한다).
    SharedPtr<const MaterialNodeSnapshot> Invalidate() noexcept;
    void Notify() noexcept;

    Allocator* allocator_;
    mutable platform::Mutex mutex_;
    Array<Entry> entries_;
    SharedPtr<const MaterialNodeSnapshot> snapshot_;
    uint64 revision_ = 1;
    uint64 nextId_ = 1;
    // 구독 목록이다(구독 객체를 잇는 이중 연결 목록). mutex_와 따로 두어 콜백이 Current를 부를 수
    // 있다.
    platform::Mutex listenerMutex_;
    MaterialNodeLibraryListener* listeners_ = nullptr;
};

} // namespace rocks::material
