#pragma once

#include <Core/Memory/SharedPtr.h>

namespace rocks::editor {

class ShellAssetBrowsing;
struct AssetBrowsingRequest;

// 이름 짓기나 에셋 고르기 요청 하나의 손잡이다(Docs/Design/RocksStrata 33.12절 10 STD451). 답을
// 기다리는 동안 요청한 쪽이 멤버로 쥔다. 놓으면(Reset, 소멸, 새 토큰 대입) 넘긴 함수를 그 자리에서
// 없애므로, 함수가 가리키는 객체보다 오래 남지 않는다. 임시 항목이나 대화상자는 닫지 않는다. 그
// 뒤의 답은 아무것도 하지 않는다. 옮길 수 있고 복사할 수 없다.
//
// 사용 예(만드는 함수가 this를 잡는다):
//   if (auto begun = browsing.BeginCreate({..., .create = ...}); begun) {
//       naming_ = Move(begun.Value());
//   }
//   ...
//   void Feature::Release() noexcept { naming_.Reset(); ... }
//
// 수명: ShellAssetBrowsing보다 늦게 사라져도 된다. 소유 스레드(UI 스레드)에서만 쓴다.
class ROCKS_EDITORFRAMEWORK_API AssetBrowsingToken final {
public:
    AssetBrowsingToken() noexcept = default;
    AssetBrowsingToken(AssetBrowsingToken&& other) noexcept;
    AssetBrowsingToken& operator=(AssetBrowsingToken&& other) noexcept;
    AssetBrowsingToken(const AssetBrowsingToken&) = delete;
    AssetBrowsingToken& operator=(const AssetBrowsingToken&) = delete;
    ~AssetBrowsingToken() noexcept;

    // 아직 답을 기다리는지다. 답했거나, 사용자가 이름 짓기를 그만두었거나, 넘긴 함수가 없었으면
    // 거짓이다.
    bool IsActive() const noexcept;

    // 넘긴 함수를 없앤다(여러 번 불러도 된다). 그 함수 안에서 불러도 된다.
    void Reset() noexcept;

private:
    friend class ShellAssetBrowsing;

    explicit AssetBrowsingToken(const SharedPtr<AssetBrowsingRequest>& request) noexcept;

    // 요청은 답을 전할 셸의 함수가 쥔다. 그 함수가 버려지면 요청도 끝난다.
    WeakPtr<AssetBrowsingRequest> request_;
};

} // namespace rocks::editor
