#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>

// 셸 self-test가 부르는 창 검사(SelfCheck)가 함께 쓰는 것이다. 버려도 되는 프로젝트에서만 에셋을
// 만든다.
namespace rocks::editor {

// condition이 거짓이면 Error를 남기고 passed를 거짓으로 한다. editor는 창의 이름, check는 맞아야
// 하는 것이다.
void ExpectSelfCheck(bool condition, StringView editor, StringView check, bool& passed) noexcept;

// path에 에셋을 만들고 연다. 오류: 만들거나 여는 오류.
Result<ObjectHandle> MakeSelfCheckAsset(EditorAssetSession& session, StringView path, TypeId type,
                                        const AssetCreateInitializer& init,
                                        Allocator& allocator) noexcept;
// 30fps로 frames프레임인 클립을 만들고 연다. 키는 없다.
Result<ObjectHandle> MakeSelfCheckClip(EditorAssetSession& session, StringView path,
                                       ObjectHandle skeleton, uint32 frames,
                                       Allocator& allocator) noexcept;

} // namespace rocks::editor
