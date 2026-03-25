#pragma once

#include <mbgl/storage/resource.hpp>
#include <mbgl/storage/response.hpp>

#include <memory>
#include <string>

namespace mbgl {

/// Abstract base class for custom protocol handlers.
///
/// Implementations provide data for resources matching a custom URL scheme
/// (e.g. "compose-resource://fonts/..."). Handlers must be thread-safe as
/// request() may be called from a background thread.
class ProtocolHandler {
public:
    virtual ~ProtocolHandler() = default;

    /// Check if this handler can process the given URL.
    virtual bool canRequest(const std::string& url) const = 0;

    /// Process the request and return a Response.
    /// Called on the resource loader thread — must be thread-safe.
    /// @param resource The full Resource object (URL, kind, priority, etc.)
    /// @return A Response containing the data or an error.
    virtual Response request(const Resource& resource) = 0;
};

/// Thread-safe singleton registry for custom protocol handlers.
///
/// Register handlers via addProtocol() before map loading begins.
/// The MainResourceLoader checks this registry before delegating to
/// built-in file sources (asset, mbtiles, network, etc.).
class ProtocolHandlerManager {
public:
    /// Get the singleton instance. Thread-safe (C++11 static init).
    static ProtocolHandlerManager* get() noexcept;

    /// Register a protocol handler for a URL scheme.
    /// If a handler is already registered for the scheme, it is replaced.
    /// @param scheme The URL scheme without "://" (e.g. "myprotocol")
    /// @param handler The handler to register (shared ownership)
    void addProtocol(const std::string& scheme, std::shared_ptr<ProtocolHandler> handler);

    /// Remove a previously registered protocol handler.
    /// @param scheme The URL scheme to unregister
    void removeProtocol(const std::string& scheme);

    /// Find the handler for a URL based on its scheme prefix.
    /// @param url The full URL to match
    /// @return The matching handler, or nullptr if none registered
    std::shared_ptr<ProtocolHandler> handlerForURL(const std::string& url) const;

private:
    ProtocolHandlerManager();
    class Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace mbgl
