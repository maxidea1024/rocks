#pragma once

#include <MaterialSchema/MaterialNodeLibrary.h>

namespace rocks::material {

// 등록이 바뀐 것을 듣는 구독 하나다. 만들면 듣기 시작하고 없어지면 그친다. 할당하지 않는다.
// 스냅숏을 오래 쥐는 쪽(쿠킹 처리기, 머티리얼 에디터)이 쉬는 동안 옛 스냅숏을 놓는 데 쓴다.
//
// 사용 예:
//   MaterialNodeLibraryListener nodes_{MaterialNodeLibrary::Get(), this, &Owner::OnNodesChanged};
//
// 스레드: 콜백은 등록을 바꾼 스레드에서 라이브러리의 구독 lock을 쥔 채 불린다. 콜백 안에서는
// Current를 불러도 되지만 등록·해제하거나 구독을 만들고 없애면 안 된다. 다른 스레드에서 구독을
// 없애면 진행 중인 콜백이 끝날 때까지 기다린다. 수명: 라이브러리보다 먼저 없어진다.
class ROCKS_MATERIALSCHEMA_API MaterialNodeLibraryListener {
public:
    using Callback = void (*)(void* context) noexcept;

    MaterialNodeLibraryListener(MaterialNodeLibrary& library, void* context,
                                Callback callback) noexcept;
    ~MaterialNodeLibraryListener() noexcept;

    MaterialNodeLibraryListener(const MaterialNodeLibraryListener&) = delete;
    MaterialNodeLibraryListener& operator=(const MaterialNodeLibraryListener&) = delete;

private:
    friend class MaterialNodeLibrary;

    MaterialNodeLibrary* library_;
    void* context_;
    Callback callback_;
    MaterialNodeLibraryListener* previous_ = nullptr;
    MaterialNodeLibraryListener* next_ = nullptr;
};

} // namespace rocks::material
