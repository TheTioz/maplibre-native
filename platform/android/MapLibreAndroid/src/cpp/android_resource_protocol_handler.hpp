#pragma once

#include <mbgl/storage/protocol_handler.hpp>

#include <android/asset_manager.h>

namespace mbgl {

/// Protocol handler for loading Android assets via NDK AAssetManager.
/// Supports URLs like: asset-resource://asset/path/to/file
class AndroidResourceProtocolHandler : public ProtocolHandler {
public:
    explicit AndroidResourceProtocolHandler(AAssetManager* assetManager);
    ~AndroidResourceProtocolHandler() override = default;

    bool canRequest(const std::string& url) const override;
    Response request(const Resource& resource) override;

private:
    AAssetManager* assetManager;
};

} // namespace mbgl
