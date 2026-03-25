#include "android_resource_protocol_handler.hpp"

#include <mbgl/storage/resource.hpp>
#include <mbgl/storage/response.hpp>
#include <mbgl/util/url.hpp>

namespace mbgl {

AndroidResourceProtocolHandler::AndroidResourceProtocolHandler(AAssetManager* assetManager_)
    : assetManager(assetManager_) {}

bool AndroidResourceProtocolHandler::canRequest(const std::string& url) const {
    return url.rfind("asset-resource://", 0) == 0;
}

Response AndroidResourceProtocolHandler::request(const Resource& resource) {
    Response response;

    // Parse URL: asset-resource://asset/path/to/file -> path/to/file
    const std::string prefix = "asset-resource://asset/";
    if (resource.url.rfind(prefix, 0) != 0) {
        response.error = std::make_unique<Response::Error>(
            Response::Error::Reason::Other,
            "Invalid asset-resource URL. Expected format: asset-resource://asset/path");
        return response;
    }

    // Extract path after prefix and decode percent-encoding
    const std::string path = mbgl::util::percentDecode(resource.url.substr(prefix.length()));

    // Open asset using NDK AAssetManager (thread-safe)
    AAsset* asset = AAssetManager_open(assetManager, path.c_str(), AASSET_MODE_BUFFER);
    
    if (asset) {
        // Read asset data
        const void* buffer = AAsset_getBuffer(asset);
        const off64_t length = AAsset_getLength64(asset);
        
        if (buffer && length > 0) {
            response.data = std::make_shared<const std::string>(
                static_cast<const char*>(buffer), 
                static_cast<size_t>(length)
            );
        } else {
            response.error = std::make_unique<Response::Error>(
                Response::Error::Reason::Other,
                "Failed to read asset: " + path
            );
        }
        
        AAsset_close(asset);
    } else {
        response.error = std::make_unique<Response::Error>(
            Response::Error::Reason::NotFound,
            "Asset not found: " + path
        );
    }

    return response;
}

} // namespace mbgl
