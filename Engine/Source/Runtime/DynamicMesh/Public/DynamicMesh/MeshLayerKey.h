#pragma once

namespace rocks {

// 속성 층은 MeshAttributes만 만든다. 층은 메시를 가리키므로 따로 있을 수 없다.
class MeshLayerKey {
    MeshLayerKey() noexcept {
    }

    friend class MeshAttributes;
};

} // namespace rocks
