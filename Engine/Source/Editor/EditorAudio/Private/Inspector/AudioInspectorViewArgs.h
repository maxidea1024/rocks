#pragma once

#include <Core/Memory/SharedPtr.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AssetKindRegistry;
class AudioInspectorPreferences;
class AudioInspectorSession;
class EditorAssetSession;
class ShellAssetBrowsing;

// Audio Inspector 화면이 쓰는 재료다. 모두 화면보다 오래 산다. 에셋 쪽은 없으면(시험) null이고 여는
// 메뉴를 누를 수 없다.
struct AudioInspectorViewArgs {
    AudioInspectorSession& session;
    AudioInspectorPreferences& preferences;
    SharedPtr<ui::TextShaper> shaper;
    EditorAssetSession* assets = nullptr;
    AssetKindRegistry* kinds = nullptr;
    ShellAssetBrowsing* browsing = nullptr;
};

} // namespace rocks::editor
